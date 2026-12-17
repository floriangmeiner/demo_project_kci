-- Wireshark dissector for the Kepler demo link: CCSDS Space Packets between
-- the STM32 and the ground station, on UDP port 5005.
--
-- Decodes the primary header of every packet, the three handshake packets
-- field by field, and each secured packet's sequence number, ciphertext and
-- tag. It can't decrypt anything: the session keys are never stored.
-- A plain packet (too short to be secured), such as the bad tag test sends,
-- is decoded and flagged.
--
-- Layouts: documentation/link_protocol.md and link_security.md.
-- Install: see tools/wireshark/README.md.

local PORT = 5005

local APID_STATUS      = 0x010
local APID_SET_OUTPUTS = 0x020
local APID_CMD_ACK     = 0x021
local APID_KEEPALIVE   = 0x022
local APID_UPDATE        = 0x023
local APID_UPDATE_REPORT = 0x024
local APID_INSTALL       = 0x025
local APID_HELLO       = 0x030
local APID_HELLO_REPLY = 0x031
local APID_FINISH      = 0x032

local PRIMARY_LEN = 6
local SECONDARY_LEN = 4   -- TM only: the uptime
local SEQ_LEN = 8
local TAG_LEN = 16
local SECURED_MIN_LEN = 31

-- Whole packet sizes, headers included
local HELLO_LEN = 39
local HELLO_REPLY_LEN = 139
local FINISH_LEN = 102
local PLAIN_LEN = {
    [APID_STATUS] = 22,
    [APID_SET_OUTPUTS] = 8,
    [APID_CMD_ACK] = 15,
    [APID_KEEPALIVE] = 7,
    [APID_UPDATE] = 10,
    [APID_UPDATE_REPORT] = 80,
    [APID_INSTALL] = 7,
}

local apid_names = {
    [APID_STATUS] = "Status",
    [APID_SET_OUTPUTS] = "Set outputs",
    [APID_CMD_ACK] = "Command acknowledgement",
    [APID_KEEPALIVE] = "Keep-alive",
    [APID_UPDATE] = "Update",
    [APID_UPDATE_REPORT] = "Update report",
    [APID_INSTALL] = "Install",
    [APID_HELLO] = "Hello",
    [APID_HELLO_REPLY] = "Hello reply",
    [APID_FINISH] = "Finish",
}

local p = Proto("kepler", "Kepler demo link")

local f = {
    -- Primary header
    version   = ProtoField.uint16("kepler.version", "Version", base.DEC,
                                  nil, 0xE000),
    ptype     = ProtoField.uint16("kepler.type", "Type", base.DEC,
                                  { [0] = "TM", [1] = "TC" }, 0x1000),
    sec_flag  = ProtoField.uint16("kepler.sec_hdr_flag",
                                  "Secondary header flag", base.DEC,
                                  nil, 0x0800),
    apid      = ProtoField.uint16("kepler.apid", "APID", base.HEX,
                                  apid_names, 0x07FF),
    seq_flags = ProtoField.uint16("kepler.seq_flags", "Sequence flags",
                                  base.DEC, { [3] = "Unsegmented" }, 0xC000),
    seq_count = ProtoField.uint16("kepler.seq_count", "Sequence count",
                                  base.DEC, nil, 0x3FFF),
    data_len  = ProtoField.uint16("kepler.data_length", "Data length",
                                  base.DEC),
    uptime    = ProtoField.uint32("kepler.uptime_ms", "Uptime (ms)",
                                  base.DEC),

    -- Handshake
    suite      = ProtoField.uint8("kepler.suite", "Suite", base.DEC,
                                  { [1] = "X25519, Ed25519, HKDF-SHA-512, " ..
                                          "ChaCha20-Poly1305" }),
    ground_key = ProtoField.bytes("kepler.ground_key",
                                  "Ground station ephemeral key"),
    sig_alg    = ProtoField.uint8("kepler.sig_alg",
                                  "Device signature algorithm", base.DEC,
                                  { [1] = "Ed25519", [2] = "ECDSA P-256" }),
    device_key = ProtoField.bytes("kepler.device_key",
                                  "STM32 ephemeral key"),
    device_sig = ProtoField.bytes("kepler.device_sig", "STM32 signature"),
    device_mac = ProtoField.bytes("kepler.device_mac", "STM32 Finished MAC"),
    ground_sig = ProtoField.bytes("kepler.ground_sig",
                                  "Ground station signature"),
    ground_mac = ProtoField.bytes("kepler.ground_mac",
                                  "Ground station Finished MAC"),

    -- Secured packets
    secured    = ProtoField.bool("kepler.secured", "Secured"),
    sec_seq    = ProtoField.uint64("kepler.sec_seq", "Sequence number",
                                   base.DEC),
    ciphertext = ProtoField.bytes("kepler.ciphertext", "Ciphertext"),
    tag        = ProtoField.bytes("kepler.tag", "Tag (Poly1305)"),

    -- Plain packets
    inputs       = ProtoField.uint8("kepler.inputs", "Inputs", base.HEX),
    outputs      = ProtoField.uint8("kepler.outputs", "Outputs", base.HEX),
    cmds_ok      = ProtoField.uint16("kepler.cmds_accepted",
                                     "Commands accepted", base.DEC),
    cmds_bad     = ProtoField.uint16("kepler.cmds_rejected",
                                     "Commands rejected", base.DEC),
    bad_tags     = ProtoField.uint16("kepler.bad_tags", "Bad tags", base.DEC),
    replays      = ProtoField.uint16("kepler.replays", "Replays", base.DEC),
    failed_hs    = ProtoField.uint16("kepler.failed_handshakes",
                                     "Failed handshakes", base.DEC),
    mask         = ProtoField.uint8("kepler.mask", "Mask", base.HEX),
    value        = ProtoField.uint8("kepler.value", "Value", base.HEX),
    tc_apid      = ProtoField.uint16("kepler.tc_apid", "TC APID", base.HEX,
                                     apid_names),
    tc_seq       = ProtoField.uint16("kepler.tc_seq", "TC sequence count",
                                     base.DEC),
    result       = ProtoField.uint8("kepler.result", "Result", base.DEC,
                                    { [0] = "Accepted", [1] = "Unknown APID",
                                      [2] = "Wrong Data length",
                                      [3] = "Invalid value" }),
    reserved     = ProtoField.uint8("kepler.reserved", "Reserved", base.HEX),
}
p.fields = f

local e_bad_length = ProtoExpert.new("kepler.bad_length.expert",
    "Datagram length doesn't match Data length",
    expert.group.MALFORMED, expert.severity.ERROR)
local e_wrong_size = ProtoExpert.new("kepler.wrong_size.expert",
    "Wrong size for this packet type",
    expert.group.MALFORMED, expert.severity.ERROR)
local e_plain = ProtoExpert.new("kepler.plain.expert",
    "Not secured: in a session the receiver refuses it as a bad tag",
    expert.group.SECURITY, expert.severity.WARN)
p.experts = { e_bad_length, e_wrong_size, e_plain }

-- The handshake packets, in the clear by design
local function dissect_handshake(tvb, tree, apid)
    local len = tvb:len()
    if apid == APID_HELLO and len == HELLO_LEN then
        tree:add(f.suite, tvb(6, 1))
        tree:add(f.ground_key, tvb(7, 32))
    elseif apid == APID_HELLO_REPLY and len == HELLO_REPLY_LEN then
        tree:add(f.uptime, tvb(6, 4))
        tree:add(f.sig_alg, tvb(10, 1))
        tree:add(f.device_key, tvb(11, 32))
        tree:add(f.device_sig, tvb(43, 64))
        tree:add(f.device_mac, tvb(107, 32))
    elseif apid == APID_FINISH and len == FINISH_LEN then
        tree:add(f.ground_sig, tvb(6, 64))
        tree:add(f.ground_mac, tvb(70, 32))
    else
        tree:add_proto_expert_info(e_wrong_size)
    end
    return ""
end

-- A secured packet: header || sequence number || ciphertext || tag
local function dissect_secured(tvb, tree)
    local len = tvb:len()
    tree:add(f.secured, true):set_generated()
    local seq = tvb(PRIMARY_LEN, SEQ_LEN)
    tree:add(f.sec_seq, seq)
    tree:add(f.ciphertext,
             tvb(PRIMARY_LEN + SEQ_LEN, len - PRIMARY_LEN - SEQ_LEN - TAG_LEN))
    tree:add(f.tag, tvb(len - TAG_LEN, TAG_LEN))
    return ", secured #" .. tostring(seq:uint64())
end

-- A plain packet, which only an attacker or a test sends once the link is
-- secured
local function dissect_plain(tvb, tree, apid)
    local len = tvb:len()
    tree:add(f.secured, false):set_generated()
    tree:add_proto_expert_info(e_plain)
    if PLAIN_LEN[apid] ~= len then
        tree:add_proto_expert_info(e_wrong_size)
        return ", PLAIN"
    end
    local d = PRIMARY_LEN
    if apid == APID_STATUS or apid == APID_CMD_ACK then
        tree:add(f.uptime, tvb(d, SECONDARY_LEN))
        d = d + SECONDARY_LEN
    end
    if apid == APID_STATUS then
        tree:add(f.inputs, tvb(d, 1))
        tree:add(f.outputs, tvb(d + 1, 1))
        tree:add(f.cmds_ok, tvb(d + 2, 2))
        tree:add(f.cmds_bad, tvb(d + 4, 2))
        tree:add(f.bad_tags, tvb(d + 6, 2))
        tree:add(f.replays, tvb(d + 8, 2))
        tree:add(f.failed_hs, tvb(d + 10, 2))
    elseif apid == APID_CMD_ACK then
        tree:add(f.tc_apid, tvb(d, 2))
        tree:add(f.tc_seq, tvb(d + 2, 2))
        tree:add(f.result, tvb(d + 4, 1))
    elseif apid == APID_SET_OUTPUTS then
        tree:add(f.mask, tvb(d, 1))
        tree:add(f.value, tvb(d + 1, 1))
    elseif apid == APID_KEEPALIVE then
        tree:add(f.reserved, tvb(d, 1))
    end
    return ", PLAIN"
end

function p.dissector(tvb, pinfo, root)
    local len = tvb:len()
    if len < PRIMARY_LEN then
        return 0
    end
    pinfo.cols.protocol = "KEPLER"

    local tree = root:add(p, tvb())
    local hdr = tree:add(tvb(0, PRIMARY_LEN), "Primary header")
    hdr:add(f.version, tvb(0, 2))
    hdr:add(f.ptype, tvb(0, 2))
    hdr:add(f.sec_flag, tvb(0, 2))
    hdr:add(f.apid, tvb(0, 2))
    hdr:add(f.seq_flags, tvb(2, 2))
    hdr:add(f.seq_count, tvb(2, 2))
    hdr:add(f.data_len, tvb(4, 2))

    -- The low 11 and 14 bits, without relying on a bit library
    local apid = tvb(0, 2):uint() % 0x800
    local seq_count = tvb(2, 2):uint() % 0x4000
    if PRIMARY_LEN + tvb(4, 2):uint() + 1 ~= len then
        tree:add_proto_expert_info(e_bad_length)
    end

    local name = apid_names[apid] or string.format("APID 0x%03x", apid)
    local info
    if apid == APID_HELLO or apid == APID_HELLO_REPLY or
            apid == APID_FINISH then
        info = dissect_handshake(tvb, tree, apid)
    elseif len >= SECURED_MIN_LEN then
        info = dissect_secured(tvb, tree)
    else
        info = dissect_plain(tvb, tree, apid)
    end

    pinfo.cols.info:set(string.format("%s, seq %d%s", name, seq_count, info))
    tree:append_text(": " .. name)
    return len
end

DissectorTable.get("udp.port"):add(PORT, p)

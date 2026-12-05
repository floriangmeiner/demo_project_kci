"""The cryptography package against the link's published test vectors.

tests/vectors/crypto_primitives.json is the file the C unit tests check
Monocypher against too, so both ends of the link are held to the same
answers. See documentation/link_security.md#testing.
"""
import hashlib
import hmac
import json
from pathlib import Path

import pytest
from cryptography.exceptions import InvalidSignature, InvalidTag
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
    Ed25519PublicKey,
)
from cryptography.hazmat.primitives.asymmetric.x25519 import (
    X25519PrivateKey,
    X25519PublicKey,
)
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.kdf.hkdf import HKDF, HKDFExpand
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat

VECTORS = json.loads(
    (Path(__file__).resolve().parents[2] / "tests" / "vectors" /
     "crypto_primitives.json").read_text(encoding="utf-8"))


def b(hex_str: str) -> bytes:
    return bytes.fromhex(hex_str)


def raw_public(key) -> bytes:
    return key.public_bytes(Encoding.Raw, PublicFormat.Raw)


def ids(section):
    return [v["source"] for v in VECTORS[section]]


# --- X25519 (RFC 7748) -------------------------------------------------------

@pytest.mark.parametrize("v", VECTORS["x25519"], ids=ids("x25519"))
def test_x25519(v):
    k = X25519PrivateKey.from_private_bytes(b(v["scalar"]))
    assert k.exchange(X25519PublicKey.from_public_bytes(b(v["u"]))) == b(v["out"])


@pytest.mark.parametrize("v", VECTORS["x25519_iterated"],
                         ids=ids("x25519_iterated"))
def test_x25519_iterated(v):
    k = u = bytes([9]) + bytes(31)
    for _ in range(v["iterations"]):
        r = X25519PrivateKey.from_private_bytes(k).exchange(
            X25519PublicKey.from_public_bytes(u))
        k, u = r, k
    assert k == b(v["out"])


def test_x25519_diffie_hellman():
    v = VECTORS["x25519_dh"]
    alice = X25519PrivateKey.from_private_bytes(b(v["alice_private"]))
    bob = X25519PrivateKey.from_private_bytes(b(v["bob_private"]))
    assert raw_public(alice.public_key()) == b(v["alice_public"])
    assert raw_public(bob.public_key()) == b(v["bob_public"])
    assert alice.exchange(bob.public_key()) == b(v["shared"])
    assert bob.exchange(alice.public_key()) == b(v["shared"])


# --- Ed25519 (RFC 8032) ------------------------------------------------------

@pytest.mark.parametrize("v", VECTORS["ed25519"], ids=ids("ed25519"))
def test_ed25519(v):
    key = Ed25519PrivateKey.from_private_bytes(b(v["seed"]))
    assert raw_public(key.public_key()) == b(v["public"])
    assert key.sign(b(v["message"])) == b(v["signature"])
    Ed25519PublicKey.from_public_bytes(b(v["public"])).verify(
        b(v["signature"]), b(v["message"]))


@pytest.mark.parametrize("v", VECTORS["ed25519"], ids=ids("ed25519"))
def test_ed25519_rejects_any_flipped_signature_bit(v):
    pub = Ed25519PublicKey.from_public_bytes(b(v["public"]))
    sig = b(v["signature"])
    for bit in range(len(sig) * 8):
        bad = bytearray(sig)
        bad[bit // 8] ^= 1 << (bit % 8)
        with pytest.raises(InvalidSignature):
            pub.verify(bytes(bad), b(v["message"]))


def test_ed25519_rejects_another_key():
    a, other = VECTORS["ed25519"][0], VECTORS["ed25519"][1]
    with pytest.raises(InvalidSignature):
        Ed25519PublicKey.from_public_bytes(b(other["public"])).verify(
            b(a["signature"]), b(a["message"]))


# --- ChaCha20-Poly1305 (RFC 8439) --------------------------------------------

@pytest.mark.parametrize("v", VECTORS["chacha20_poly1305"],
                         ids=ids("chacha20_poly1305"))
def test_aead(v):
    aead = ChaCha20Poly1305(b(v["key"]))
    sealed = b(v["ciphertext"]) + b(v["tag"])
    assert aead.encrypt(b(v["nonce"]), b(v["plaintext"]), b(v["aad"])) == sealed
    assert aead.decrypt(b(v["nonce"]), sealed, b(v["aad"])) == b(v["plaintext"])


def test_aead_rejects_any_flipped_bit():
    v = VECTORS["chacha20_poly1305"][0]
    aead = ChaCha20Poly1305(b(v["key"]))
    sealed, aad = b(v["ciphertext"]) + b(v["tag"]), b(v["aad"])
    for bit in range(len(sealed) * 8):
        bad = bytearray(sealed)
        bad[bit // 8] ^= 1 << (bit % 8)
        with pytest.raises(InvalidTag):
            aead.decrypt(b(v["nonce"]), bytes(bad), aad)
    for bit in range(len(aad) * 8):
        bad = bytearray(aad)
        bad[bit // 8] ^= 1 << (bit % 8)
        with pytest.raises(InvalidTag):
            aead.decrypt(b(v["nonce"]), sealed, bytes(bad))


def test_aead_rejects_another_nonce():
    v = VECTORS["chacha20_poly1305"][0]
    nonce = bytearray(b(v["nonce"]))
    nonce[-1] ^= 1   # the next sequence number, as the link would use
    with pytest.raises(InvalidTag):
        ChaCha20Poly1305(b(v["key"])).decrypt(
            bytes(nonce), b(v["ciphertext"]) + b(v["tag"]), b(v["aad"]))


# --- HMAC-SHA-512 (RFC 4231) and HKDF-SHA-512 --------------------------------

@pytest.mark.parametrize("v", VECTORS["hmac_sha512"], ids=ids("hmac_sha512"))
def test_hmac_sha512(v):
    mac = hmac.new(b(v["key"]), b(v["data"]), hashlib.sha512).digest()
    assert mac == b(v["hmac_sha512"])


@pytest.mark.parametrize("v", VECTORS["hkdf_sha512"], ids=ids("hkdf_sha512"))
def test_hkdf_sha512(v):
    # Extract then expand separately, as the key schedule does
    prk = hmac.new(b(v["salt"]), b(v["ikm"]), hashlib.sha512).digest()
    assert prk == b(v["prk"])
    okm = HKDFExpand(hashes.SHA512(), len(b(v["okm"])), b(v["info"])).derive(prk)
    assert okm == b(v["okm"])
    # And in one call
    assert HKDF(hashes.SHA512(), len(b(v["okm"])), b(v["salt"]) or None,
                b(v["info"])).derive(b(v["ikm"])) == b(v["okm"])

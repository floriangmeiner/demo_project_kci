# mk/version.mk: the image version and build ID, from Git.
#
# Included by stage2/Makefile and app/Makefile, which set first:
#   VERSION_OVERRIDE  the version to use instead of the tag's, from
#                     STAGE2_VERSION or APP_VERSION; empty for the tag's
# Sets:
#   IMAGE_VERSION  the latest vX.Y.Z tag packed as X << 24 | Y << 16 | Z,
#                  or VERSION_OVERRIDE
#   IMAGE_COMMIT   the commit hash, 40 hex digits
#   IMAGE_DIRTY    1 if git status --porcelain shows anything, else 0
#   FW_VERSION     git describe, with -dirty on the same test
#
# RELEASE=1 on the command line stops the build if HEAD isn't exactly on a
# vX.Y.Z tag, the tree is dirty, or a version override is given.
# tools/boot/git_version.py does the work; it needs only Python's standard
# library. See documentation/build_system.md#image-versions.

RELEASE ?= 0

GIT_VERSION_TOOL := $(ROOT)/tools/boot/git_version.py
GIT_VERSION := $(shell python3 $(GIT_VERSION_TOOL) --repo $(ROOT) \
  $(if $(filter 1,$(RELEASE)),--release) \
  $(if $(VERSION_OVERRIDE),--override $(VERSION_OVERRIDE)) 2>&1)
ifneq ($(.SHELLSTATUS),0)
  $(error $(GIT_VERSION))
endif

IMAGE_VERSION := $(word 1,$(GIT_VERSION))
IMAGE_COMMIT  := $(word 2,$(GIT_VERSION))
IMAGE_DIRTY   := $(word 3,$(GIT_VERSION))
FW_VERSION    := $(word 4,$(GIT_VERSION))

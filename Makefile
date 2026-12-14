# InfuSafe-QNX
# Host (Linux) build by default. When QNX_HOST is set, delegate to the
# qcc makefile. See BUILD.md.

ifeq ($(QNX_HOST),)
include mk/linux.mk
else
include mk/qnx.mk
endif

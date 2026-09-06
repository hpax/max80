# Extra flags during tools build
riscv_target_flags =	-Os -ggdb3 -mtune=size \
			-fno-pic -fno-pie -ftls-model=local-exec \
			-frename-registers -fshort-enums -fshort-wchar \
			-ffunction-sections -fdata-sections \
			-mshorten-memrefs -mstrict-align -fno-exceptions \
			-malign-data=natural \
			-mpreferred-stack-boundary=3 \
			-falign-functions=4 \
			-falign-labels=4

# Additional flags for C++
riscv_cxx_flags =	-fno-rtti

# Additional flags during application build
riscv_flags =		$(riscv_target_flags) \
			-fvisibility=hidden \
			-flto -fwrapv -fno-strict-aliasing

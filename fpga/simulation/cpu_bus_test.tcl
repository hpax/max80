# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

set BreakOnAssertion 1
onerror {quit -code 1}
onbreak {quit -code 1}
run -all
quit -code 0

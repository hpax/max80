
set BreakOnAssertion 1
onerror {quit -code 1}
onbreak {quit -code 1}
run -all
quit -code 0

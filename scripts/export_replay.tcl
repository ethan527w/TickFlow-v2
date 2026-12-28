# Run from the directory containing normal/ and gap/ after check_reset.py.
# Writes named bitstream/probe pairs only. No Hardware Manager connection.
if {$argc != 1 || [lindex $argv 0] ni {normal gap}} {
    error "Specify normal or gap"
}
set profile [lindex $argv 0]
set out [file normalize images/$profile]
foreach ext {bit ltx} {
    if {[file exists $out.$ext]} { error "Output already exists: $out.$ext" }
}
open_project $profile/tickflow_$profile.xpr
set run [get_runs impl_1]
if {[get_property NEEDS_REFRESH $run] ||
    ![string match "*Complete*" [get_property STATUS $run]]} {
    error "Expected completed, current implementation"
}
foreach file {packets.mem lengths.mem} {
    set mem [get_files -quiet */$file]
    if {[llength $mem] != 1 || [file tail [file dirname $mem]] ne $profile} {
        error "Wrong memory file: $mem"
    }
}
open_run impl_1
set result [report_timing_summary -return_string]
if {![string match "*All user specified timing constraints are met.*" $result]} {
    error "Timing check failed"
}
set ram [get_cells -hier -filter {NAME =~ g_replay.u_packet/* && REF_NAME =~ RAMB*}]
if {[llength $ram] != 1} { error "Expected one replay block RAM, found $ram" }
puts "REPLAY_RAM $ram"
foreach cell {u_button u_lock} {
    set regs [get_cells -hier -filter "NAME =~ $cell/release_pipe_reg* && ASYNC_REG == TRUE"]
    if {[llength $regs] != 3} { error "Check $cell synchronization chain: $regs" }
    puts "RELEASE_CHAIN $regs"
}
file mkdir [file dirname $out]
write_debug_probes $out.ltx
write_bitstream $out.bit
puts "REPLAY_IMAGE $out.bit $out.ltx"
close_project

# Run in a fresh Vivado batch session. Never overwrite a project or start runs.
# vivado -mode batch -source scripts/create_replay.tcl -tclargs E:/tickflow_replay
if {$argc != 1} { error "Pass the output directory as the only Tcl argument" }
if {[llength [get_projects -quiet]]} { error "Use a fresh Vivado session" }
set out [file normalize [lindex $argv 0]]
set here [file dirname [file normalize [info script]]]
foreach profile {normal gap} {
    if {[file exists $out/$profile]} { error "Already exists: $out/$profile" }
}
foreach profile {normal gap} {
    create_project tickflow_$profile $out/$profile -part xc7a100tfgg484-2
    set tickflow_profile $profile
    source $here/setup_ax7103b.tcl
    if {[llength [get_files -quiet *.mem]] != 2 ||
        [get_property top [get_filesets sources_1]] ne "tickflow_board_top" ||
        [get_property CONFIG.C_DATA_DEPTH [get_ips ila_bbo]] != 4096} {
        error "Incomplete replay project: $profile"
    }
    puts "REPLAY_READY $profile [get_files *.mem]"
    close_project
}

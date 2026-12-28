# Run once per fresh project from create_replay.tcl, in its project directory.
# vivado -mode batch -source ../src/scripts/verify_reset.tcl -tclargs normal
if {$argc != 1 || [lindex $argv 0] ni {normal gap}} {
    error "Specify normal or gap"
}
set profile [lindex $argv 0]
open_project tickflow_$profile.xpr
foreach run {synth_1 impl_1} {
    if {[get_property STATUS [get_runs $run]] ne "Not started"} {
        error "Expected a fresh $run. Existing results will not be reset."
    }
    if {$run eq "synth_1"} {
        launch_runs synth_1 -jobs 3
    } else {
        launch_runs impl_1 -to_step route_design -jobs 3
    }
    wait_on_run $run
    set status [get_property STATUS [get_runs $run]]
    puts "RESET_RUN $profile $run $status"
    if {![string match "*Complete*" $status]} { error "$run failed: $status" }
}
open_run impl_1
report_drc -checks [get_drc_checks REQP-1840] -file reset_bram.rpt
check_timing -verbose -file reset_timing.rpt
report_timing_summary -file reset_summary.rpt
report_utilization -file reset_utilization.rpt
report_methodology -file reset_methodology.rpt
puts "RESET_REPORTS $profile [pwd]"
close_project

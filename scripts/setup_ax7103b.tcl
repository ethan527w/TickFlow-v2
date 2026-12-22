# Source in an open xc7a100tfgg484-2 project. No runs or hardware programming.
# Works from the repository or next to the three staged board RTL files.
proc tickflow_setup {dir} {
    if {[get_property PART [current_project]] ne "xc7a100tfgg484-2"} {
        error "Expected AX7103B (xc7a100tfgg484-2)"
    }
    set repo [file dirname $dir]
    if {[file exists $dir/tickflow_board_top.sv]} {
        set files [list $dir/tickflow_board_top.sv $dir/reset_synchronizer.sv $dir/packet_generator.sv]
    } else {
        set files [glob $repo/rtl/*/*.sv]
    }
    foreach src $files {
        if {![llength [get_files -quiet */[file tail $src]]]} {
            add_files -norecurse -fileset sources_1 [list $src]
        }
    }
    if {![llength [get_files -quiet */tickflow_top.sv]]} {
        error "Missing TickFlow core sources"
    }
    # Reuse the board constraints already entered in the user's project.
    if {[llength [get_files -quiet */tickflow_timing.xdc]]} {
        set f [open [lindex [get_files */tickflow_timing.xdc] 0] r]
        set constraints [read $f]
        close $f
        if {[regexp -line {^\s*create_clock.*get_ports\s+clk\]} $constraints] ||
            ![string match *sys_clk_p* $constraints]} {
            error "Replace the core-only XDC with constraints/ax7103b.xdc before switching top"
        }
    } elseif {![llength [get_files -quiet */ax7103b.xdc]]} {
        add_files -fileset constrs_1 -norecurse [list $repo/constraints/ax7103b.xdc]
    }

    if {![llength [get_ips -quiet clk_wiz_0]]} {
        create_ip -name clk_wiz -vendor xilinx.com -library ip -module_name clk_wiz_0
        set_property -dict [list CONFIG.PRIM_SOURCE Differential_clock_capable_pin \
            CONFIG.PRIM_IN_FREQ 200.000 CONFIG.CLKOUT1_REQUESTED_OUT_FREQ 50.000 \
            CONFIG.USE_LOCKED true CONFIG.USE_RESET false] [get_ips clk_wiz_0]
    }
    set wiz [get_ips clk_wiz_0]
    if {[get_property CONFIG.PRIM_IN_FREQ $wiz] != 200 ||
        [get_property CONFIG.CLKOUT1_REQUESTED_OUT_FREQ $wiz] != 50 ||
        [get_property CONFIG.PRIM_SOURCE $wiz] ne "Differential_clock_capable_pin" ||
        ![get_property CONFIG.USE_LOCKED $wiz] || [get_property CONFIG.USE_RESET $wiz]} {
        error "Expected differential 200 MHz to 50 MHz clk_wiz_0 with locked and no reset"
    }
    set widths {1 1 1 8 1 1 1 1 32 39 1 32 39 3 1 1 1}
    if {![llength [get_ips -quiet ila_bbo]]} {
        create_ip -name ila -vendor xilinx.com -library ip -module_name ila_bbo
        set_property CONFIG.C_NUM_OF_PROBES [llength $widths] [get_ips ila_bbo]
        set params [list CONFIG.C_DATA_DEPTH 1024 CONFIG.C_INPUT_PIPE_STAGES 0]
        set i 0
        foreach width $widths {
            lappend params CONFIG.C_PROBE${i}_WIDTH $width
            incr i
        }
        set_property -dict $params [get_ips ila_bbo]
    }
    set ila [get_ips ila_bbo]
    if {[get_property CONFIG.C_NUM_OF_PROBES $ila] != [llength $widths] ||
        [get_property CONFIG.C_DATA_DEPTH $ila] != 1024 ||
        [get_property CONFIG.C_INPUT_PIPE_STAGES $ila] != 0} {
        error "ila_bbo configuration mismatch"
    }
    set i 0
    foreach width $widths {
        if {[get_property CONFIG.C_PROBE${i}_WIDTH $ila] != $width} {
            error "ila_bbo probe $i width mismatch"
        }
        incr i
    }
    generate_target all [get_ips {clk_wiz_0 ila_bbo}]
    set_property top tickflow_board_top [get_filesets sources_1]
    update_compile_order -fileset sources_1
    puts "TickFlow AX7103B configured. Check the hierarchy before synthesis."
}
tickflow_setup [file dirname [file normalize [info script]]]

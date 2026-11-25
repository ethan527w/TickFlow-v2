VERILATOR  = verilator
VFLAGS     = -Wall --cc --exe --build --trace -j 0
RTL_COMMON = ../rtl/common
RTL_PARSER = ../rtl/parser
RTL_ITCH   = ../rtl/itch

.PHONY: all skid gearbox parser framer lint_framer clean

all: skid gearbox parser framer

skid: $(RTL_COMMON)/axis_skid_buffer.sv tb_skid_buffer.cpp
	$(VERILATOR) $(VFLAGS) --Mdir obj_skid $^ -o sim_skid
	./obj_skid/sim_skid

gearbox: $(RTL_COMMON)/axis_gearbox_8_to_64.sv tb_gearbox_8_to_64.cpp
	$(VERILATOR) $(VFLAGS) --Mdir obj_gearbox $^ -o sim_gearbox
	./obj_gearbox/sim_gearbox

parser: $(RTL_PARSER)/eth_ipv4_udp_parser.sv tb_eth_ipv4_udp_parser.cpp
	$(VERILATOR) $(VFLAGS) --Mdir obj_parser $^ -o sim_parser
	./obj_parser/sim_parser

framer: $(RTL_ITCH)/moldudp64_framer.sv tb_moldudp64_framer.cpp
	$(VERILATOR) $(VFLAGS) --assert --Mdir obj_framer $^ -o sim_framer
	./obj_framer/sim_framer

lint_framer:
	$(VERILATOR) --lint-only -Wall --assert --Mdir obj_framer --top-module moldudp64_framer $(RTL_ITCH)/moldudp64_framer.sv

clean:
	rm -rf obj_* *.vcd
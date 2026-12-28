
VERILATOR  = verilator
VFLAGS     = -Wall --cc --exe --build --trace -j 0

RTL_COMMON = ../rtl/common
RTL_PARSER = ../rtl/parser
RTL_ITCH   = ../rtl/itch

RTL_ORDERBOOK = ../rtl/orderbook

ORDERBOOK_RTL := $(RTL_ORDERBOOK)/order_book.sv
ORDERBOOK_TB  := tb_order_book.cpp

FRAMER_RTL := $(RTL_ITCH)/moldudp64_framer.sv
ITCH_RTL   := $(RTL_ITCH)/itch_decoder.sv
FILTER_RTL := $(RTL_ITCH)/stock_locate_filter.sv

PIPELINE_RTL := $(FRAMER_RTL) \
                $(ITCH_RTL) \
                $(RTL_ITCH)/itch_pipeline.sv

ITCH_TB     := tb_itch_decoder.cpp
PIPELINE_TB := tb_itch_pipeline.cpp

TOP_RTL := ../rtl/top/tickflow_top.sv \
           $(RTL_COMMON)/axis_gearbox_8_to_64.sv \
           $(RTL_COMMON)/axis_skid_buffer.sv \
           $(RTL_PARSER)/eth_ipv4_udp_parser.sv \
           $(PIPELINE_RTL) $(FILTER_RTL) $(ORDERBOOK_RTL)

TOP_HEADERS := tickflow_test.hpp order_book_model.hpp

.PHONY: all skid gearbox parser framer itch pipeline orderbook filter top top_params perf random validity \
        lint_framer lint_itch lint_pipeline lint_orderbook lint_top board replay check reset_sweep clean

all: skid gearbox parser framer itch pipeline orderbook filter

check: lint_top all top top_params random validity board replay perf

# ============================================================
# M1 / M2 - Common Modules
# ============================================================

skid: $(RTL_COMMON)/axis_skid_buffer.sv tb_skid_buffer.cpp
	$(VERILATOR) $(VFLAGS) --Mdir obj_skid $^ -o sim_skid
	./obj_skid/sim_skid

gearbox: $(RTL_COMMON)/axis_gearbox_8_to_64.sv tb_gearbox_8_to_64.cpp
	$(VERILATOR) $(VFLAGS) --Mdir obj_gearbox $^ -o sim_gearbox
	./obj_gearbox/sim_gearbox

# ============================================================
# M3 - Ethernet / IPv4 / UDP Parser
# ============================================================

parser: $(RTL_PARSER)/eth_ipv4_udp_parser.sv tb_eth_ipv4_udp_parser.cpp
	$(VERILATOR) $(VFLAGS) --Mdir obj_parser $^ -o sim_parser
	./obj_parser/sim_parser

# ============================================================
# M4a - MoldUDP64 Framer
# ============================================================

framer: $(FRAMER_RTL) tb_moldudp64_framer.cpp
	$(VERILATOR) $(VFLAGS) --assert \
		--top-module moldudp64_framer \
		--Mdir obj_framer $^ -o sim_framer
	./obj_framer/sim_framer

lint_framer:
	$(VERILATOR) --lint-only -Wall --assert \
		--Mdir obj_framer \
		--top-module moldudp64_framer \
		$(FRAMER_RTL)

# ============================================================
# M4b - ITCH Decoder
# ============================================================

itch: $(ITCH_RTL) $(ITCH_TB)
	$(VERILATOR) $(VFLAGS) \
		--top-module itch_decoder \
		--Mdir obj_itch \
		-CFLAGS "-std=c++17" \
		-o sim_itch $^
	./obj_itch/sim_itch

lint_itch:
	$(VERILATOR) --lint-only -Wall \
		--top-module itch_decoder \
		$(ITCH_RTL)

# ============================================================
# M4 - Integrated ITCH Pipeline
# ============================================================

pipeline: $(PIPELINE_RTL) $(PIPELINE_TB)
	$(VERILATOR) $(VFLAGS) \
		--top-module itch_pipeline \
		--public-flat-rw \
		--Mdir obj_pipeline \
		-CFLAGS "-std=c++17" \
		-o sim_pipeline $^
	./obj_pipeline/sim_pipeline

lint_pipeline:
	$(VERILATOR) --lint-only -Wall \
		--top-module itch_pipeline \
		$(PIPELINE_RTL)

# ============================================================
# M5 - Order Book
# ============================================================

orderbook: $(ORDERBOOK_RTL) $(ORDERBOOK_TB) order_book_model.hpp
	$(VERILATOR) $(VFLAGS) --assert -Wno-fatal \
		--top-module order_book \
		--Mdir obj_orderbook \
		-CFLAGS "-std=c++17" \
		-o sim_orderbook $(ORDERBOOK_RTL) $(ORDERBOOK_TB)
	./obj_orderbook/sim_orderbook

lint_orderbook:
	$(VERILATOR) --lint-only -Wall --assert \
		--top-module order_book \
		$(ORDERBOOK_RTL)

# ============================================================
# M6 - Keep the top-level simulations separate during integration.
# ============================================================

filter: $(FILTER_RTL) tb_stock_locate_filter.cpp
	$(VERILATOR) $(VFLAGS) --assert \
		--top-module stock_locate_filter \
		--Mdir obj_filter -CFLAGS "-std=c++17" -o sim_filter $^
	./obj_filter/sim_filter

# Keep the known unused stock-locate field visible, but reject wiring faults.
TOP_CHECKS := --assert -Wno-fatal -Werror-IMPLICIT -Werror-PINMISSING \
              -Werror-UNDRIVEN -Werror-WIDTH -Werror-MULTIDRIVEN

lint_top: $(TOP_RTL)
	$(VERILATOR) --lint-only -Wall $(TOP_CHECKS) --top-module tickflow_top $^

# Toggle bit 15 of each default. Use a separate build directory so the
# default run still exercises the RTL defaults without parameter overrides.
top_params: OVERRIDES := "-GTARGET_PORT=16'd45113" "-GTARGET_STOCK_LOCATE=16'd32769"
top_params: TB_FLAGS := -DTEST_PORT=45113 -DTEST_LOCATE=32769
top top_params: $(TOP_RTL) tb_tickflow_top.cpp $(TOP_HEADERS) random_orders.hpp
	$(VERILATOR) $(VFLAGS) $(TOP_CHECKS) $(OVERRIDES) \
		--top-module tickflow_top \
		--Mdir obj_$@ \
		-CFLAGS "-std=c++17 $(TB_FLAGS)" \
		-o sim_top $(TOP_RTL) tb_tickflow_top.cpp
	./obj_$@/sim_top

SEED ?= 0x5449434B
random: top
	./obj_top/sim_top random $(SEED)

validity: $(TOP_RTL) tb_tickflow_validity.cpp $(TOP_HEADERS)
	$(VERILATOR) $(VFLAGS) $(TOP_CHECKS) --public-flat-rw \
		--top-module tickflow_top --Mdir obj_validity \
		-CFLAGS "-std=c++17" -o sim_validity $(TOP_RTL) tb_tickflow_validity.cpp
	./obj_validity/sim_validity

BOARD_RTL := ../rtl/top/tickflow_board_top.sv ../rtl/board/reset_synchronizer.sv \
             ../rtl/board/packet_generator.sv ../rtl/board/packet_replay.sv

board: $(TOP_RTL) $(BOARD_RTL) board_sim.sv tb_board.cpp $(TOP_HEADERS)
	$(VERILATOR) $(VFLAGS) $(TOP_CHECKS) --top-module board_sim --Mdir obj_board \
		-CFLAGS "-std=c++17" -o sim_board $(TOP_RTL) $(BOARD_RTL) board_sim.sv tb_board.cpp
	./obj_board/sim_board

# Use the very same ROM pair as each Vivado project. No file copying or renaming.
replay: $(TOP_RTL) $(BOARD_RTL) board_sim.sv tb_replay.cpp $(TOP_HEADERS)
	python3 ../scripts/build_replay.py --check
	$(VERILATOR) $(VFLAGS) $(TOP_CHECKS) --top-module board_sim --Mdir obj_replay \
		-GREPLAY=1 -CFLAGS "-std=c++17" -o sim_replay $(TOP_RTL) $(BOARD_RTL) board_sim.sv tb_replay.cpp
	cd ../vectors/ax7103b/normal && ../../../tb/obj_replay/sim_replay normal ../../../tb/obj_replay/normal.csv
	cd ../vectors/ax7103b/gap && ../../../tb/obj_replay/sim_replay gap ../../../tb/obj_replay/gap.csv

# Extended board regression. Interrupt every offset in the two fixed workloads.
reset_sweep: replay
	cd ../vectors/ax7103b/normal && ../../../tb/obj_replay/sim_replay normal ../../../tb/obj_replay/normal_sweep.csv --sweep
	cd ../vectors/ax7103b/gap && ../../../tb/obj_replay/sim_replay gap ../../../tb/obj_replay/gap_sweep.csv --sweep

# Observe order-book handshakes and FSM residency without changing the RTL.
perf: $(TOP_RTL) tb_tickflow_perf.cpp $(TOP_HEADERS)
	$(VERILATOR) $(VFLAGS) $(TOP_CHECKS) --public-flat-rw \
		--top-module tickflow_top --Mdir obj_perf \
		-CFLAGS "-std=c++17" -o sim_perf $(TOP_RTL) tb_tickflow_perf.cpp
	./obj_perf/sim_perf obj_perf/perf.csv

# ============================================================
# Cleanup
# ============================================================

clean:
	rm -rf obj_* *.vcd

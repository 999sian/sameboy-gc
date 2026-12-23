# Input-lag test ROM (needs RGBDS).
INC := ../../third_party/SameBoy/BootROMs
lag.gb: lag.asm
	rgbasm -I $(INC) -o lag.o lag.asm
	rgblink -o $@ lag.o
	rgbfix -v -p 0xFF -t LAGTEST $@
	rm -f lag.o

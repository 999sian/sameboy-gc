# Rewind test ROM: the real-time clock and cartridge RAM (needs RGBDS).
INC := ../../third_party/SameBoy/BootROMs
rtcsram.gb: rtcsram.asm
	rgbasm -I $(INC) -o rtcsram.o rtcsram.asm
	rgblink -o $@ rtcsram.o
	rgbfix -v -s -l 0x33 -m 0x10 -r 3 -t RTCSRAMTEST -p 0xFF $@
	rm -f rtcsram.o

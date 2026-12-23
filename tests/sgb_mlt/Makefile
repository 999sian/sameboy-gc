# SGB multiplayer test ROM (needs RGBDS).
INC := ../../third_party/SameBoy/BootROMs
sgb_mlt.gb: sgb_mlt.asm
	rgbasm -I $(INC) -o sgb_mlt.o sgb_mlt.asm
	rgblink -o $@ sgb_mlt.o
	rgbfix -v -s -l 0x33 -t SGBMLTTEST -p 0xFF $@
	rm -f sgb_mlt.o

# make SAN=-fsanitize=address,undefined   if the sanitizer runtimes are installed

sim: sim.cpp ../src/ui.h ../src/gfx.h ../src/model.h ../src/font_data.h ../src/signatures.h
	$(CXX) -std=c++17 -O1 -g $(SAN) -Wall -Wno-unused -Wno-stringop-truncation -Wno-format-truncation -Istubs -I../src $< -o $@

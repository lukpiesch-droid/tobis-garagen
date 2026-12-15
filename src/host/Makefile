M=third/mbedtls-3.6.4
FW=../firmware/TobiGarage
CXXFLAGS=-std=c++17 -O1 -g -Wall -I$(M)/include -Ithird -DTG_HOST
SRC=host_main.cpp $(FW)/tg_core.cpp $(FW)/tg_api.cpp $(FW)/tg_crypto.cpp
tgsim: $(SRC) $(FW)/*.h third/cJSON.o
	g++ $(CXXFLAGS) -o tgsim $(SRC) third/cJSON.o $(M)/library/libmbedcrypto.a
third/cJSON.o: third/cJSON.c
	gcc -O2 -c -o third/cJSON.o third/cJSON.c

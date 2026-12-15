#!/bin/sh
# Holt mbedTLS und cJSON für die PC-Simulation
set -e
cd "$(dirname "$0")"
mkdir -p third && cd third
curl -sSL -o mbedtls.tar.bz2 https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.4/mbedtls-3.6.4.tar.bz2
tar xjf mbedtls.tar.bz2 && make -C mbedtls-3.6.4/library -j2
curl -sSL -o cJSON.c https://raw.githubusercontent.com/DaveGamble/cJSON/master/cJSON.c
curl -sSL -o cJSON.h https://raw.githubusercontent.com/DaveGamble/cJSON/master/cJSON.h

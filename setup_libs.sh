#!/bin/bash
# Fetches the framework version TeddyBox is built and tested with:
# ESP-IDF v5.5.6 (supported by Espressif until January 2028)
set -e
IDF_TAG=${IDF_TAG:-v5.5.6}

if [ ! -d esp-idf ]; then
    echo "[SETUP] ESP-IDF $IDF_TAG"
    git clone --depth 1 -b $IDF_TAG --recurse-submodules --shallow-submodules https://github.com/espressif/esp-idf.git
fi
(cd esp-idf && ./install.sh esp32s3)

#!/bin/bash

# Check if the script is sourced
if [[ "${BASH_SOURCE[0]}" == "${0}" ]]; then
    echo "Error: This script should be sourced, not executed directly."
    echo "  Execute: '. ${0}' in your shell"
    exit 1
fi

echo "[ENV] Setting the IDF path"
export IDF_PATH=$PWD/esp-idf

echo "[ENV] Exporting IDF vars"
. $IDF_PATH/export.sh

echo "[ENV] Done"

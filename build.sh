#!/bin/sh
# Build the Born compiler on Linux.
set -e
cd "$(dirname "$0")"
g++ -O2 -std=c++17 -o born src/born.cpp
echo "Built ./born"

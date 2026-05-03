#!/usr/bin/env bash
set -e

echo "Building loc_service_race_tester..."
g++ -std=c++17 -pthread -W -Wall -o tests/loc_service_race_tester \
    tests/loc_service_race_tester.cpp src/*.cpp

echo ""
echo "Running race tester for at least 30 seconds..."
./tests/loc_service_race_tester --duration 30 --threads 8 --verbose
EXITCODE=$?

echo ""
echo "Race tester exited with code $EXITCODE"
if [ "$EXITCODE" -ne 0 ]; then
    echo "TEST FAILED"
    exit 1
fi

echo "TEST PASSED"
exit 0

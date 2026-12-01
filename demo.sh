#!/bin/bash
# Demo helper: compile, run the checks, then show the interactive menu.
gcc -Wall -Wextra -pedantic -o translate address_translation.c || exit 1
bash tests/run_tests.sh
echo
echo "Starting the interactive menu (feed tests/session_menu.txt, or type your own)..."
./translate < tests/session_menu.txt

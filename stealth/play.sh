#!/bin/bash
# the PC game, with its saves and scores in data/
cd "$(dirname "$0")/.."
exec build/pd."$(uname -m)" --savedir ./data "$@"

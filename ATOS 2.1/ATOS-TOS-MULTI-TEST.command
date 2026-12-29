#!/bin/zsh
# Dwa programy TOS naraz (tools/tos_multi_test.py) -> work/TOS-MULTI.TXT
cd -- "${0:A:h}"
export PATH=/usr/local/bin:/opt/homebrew/bin:$PATH
python3 tools/tos_multi_test.py 2>&1 | tee work/tos-multi.out

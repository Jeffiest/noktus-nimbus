#!/bin/bash
# Fails if a PS2 term, or a Chronicle or Kazarov type, reaches Noktus's public headers.
cd "$(dirname "$0")/.."
words='\bsce[A-Z]|\bGS\b|\bGs[A-Z]|\bTBP|\bCBP\b|\bTEXA\b|\bTEX[01]\b|\btex0\b|\bCLUT\b|\bclut\b|[Pp]alette|\bVRAM\b|\bVU[01]\b|\bPS2\b|gfx::|dc::|[Kk]azarov|[Cc]hronicle|0x80'
if grep -rnE "$words" --include='*.hpp' include/; then
    echo "PS2 or host terms in the public interface"
    exit 1
fi
echo "interface clean"

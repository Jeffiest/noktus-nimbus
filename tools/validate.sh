#!/bin/bash
# Builds Noktus, then runs each test CMakeLists.txt names under the Vulkan validation layer, with synchronisation checks on, across submissions too. Fails on a failed build or test, a test that's missing,
# any validation error, and if the layer didn't load, which would otherwise look clean.
# The 26.08 SDK has no layer, so a copy lives in MoonSea/tools/validation: the 23.08 SDK's library, with its JSON pointing beside it.
HERE="$(cd "$(dirname "$0")/.." && pwd)"
LAYER=/mnt/Home/GitHub/MoonSea/tools/validation
NAMES=$(grep -oE '^ *add_executable\(noktus_[a-z0-9_]+' "$HERE/CMakeLists.txt" | sed 's/.*(//' | tr '\n' ' ')
TESTS=$(echo "$NAMES" | wc -w)
OUT=$("$HERE/tools/harness/sdk.sh" "export PATH=/usr/lib/sdk/llvm22/bin:\$PATH LD_LIBRARY_PATH=/usr/lib/sdk/llvm22/lib; cd '$HERE'
    if ! BUILD=\$(cmake --build build -j4 2>&1); then
        echo \"\$BUILD\" | tail -20
        echo 'BUILD FAILED'
        exit 1
    fi
    # The layer is older than VK_EXT_present_timing and can't follow it, so frames sent with a time aren't checked here.
    export NOKTUS_NO_TARGET_TIMES=1
    export VK_LAYER_PATH=$LAYER VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
        VK_LAYER_ENABLES='VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT:VALIDATION_CHECK_ENABLE_SYNCHRONIZATION_VALIDATION_QUEUE_SUBMIT' VK_LOADER_DEBUG=layer
    for test in $NAMES; do
        \"build/\$test\" 2>&1
        status=\$?
        echo \"TEST RAN: \$test\"
        [ \$status -eq 0 ] || echo \"TEST FAILED: \$test exit \$status\"
    done
    echo ALL TESTS TRIED")
if echo "$OUT" | grep -q '^BUILD FAILED'; then
    echo "$OUT"
    echo "validation: the build failed"
    exit 1
fi
echo "$OUT" | grep -E 'passed|FAILED|clean shutdown'
STATUS=0
RAN=$(echo "$OUT" | grep -c '^TEST RAN: ')
if ! echo "$OUT" | grep -q '^ALL TESTS TRIED' || [ "$RAN" -ne "$TESTS" ]; then
    echo "validation: ran $RAN of $TESTS tests"
    STATUS=1
fi
if ! echo "$OUT" | grep -q 'Insert instance layer "VK_LAYER_KHRONOS_validation"'; then
    echo "validation: the layer didn't load"
    STATUS=1
fi
if echo "$OUT" | grep -q 'TEST FAILED'; then
    STATUS=1
fi
ERRORS=$(echo "$OUT" | grep -cE 'Validation Error|VUID-|SYNC-HAZARD')
if [ "$ERRORS" -ne 0 ]; then
    echo "$OUT" | grep -oE '(VUID-[A-Za-z0-9_-]+|SYNC-HAZARD-[A-Z-]+|UNASSIGNED-[A-Za-z0-9_-]+)' | sort | uniq -c | sort -rn
    echo "validation: $ERRORS errors"
    STATUS=1
fi
[ $STATUS -eq 0 ] && echo "validation clean"
exit $STATUS

#!/usr/bin/env bash
# mayhem/build.sh — build the esp-claw fuzz harnesses and the host test suite.
#
# esp-claw is ESP-IDF firmware; there is no host build upstream except the endpoint/runtime host
# test (components/claw_modules/claw_endpoint/test_host). Its run_tests.py compiles the portable C
# sources directly against the stub ESP-IDF headers in test_host/include; this script does the same
# for the fuzzed modules. cJSON (the espressif/cjson managed component, not in git) comes from the
# image at /opt/toolchains/deps/cjson-*.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${SRC:=/mayhem}"
: "${CJSON_DIR:=/opt/toolchains/deps/cjson-1.7.18}"
cd "$SRC"

OUT="$SRC/mayhem/build"          # gitignored by upstream's `build/` rule
mkdir -p "$OUT"

M=components/claw_modules
T=$M/claw_endpoint/test_host
IR=components/lua_modules/lua_module_ir
COMMON=(-std=gnu11 -include "$T/include/host_compat.h" -I"$T/include" -I"$CJSON_DIR/include")
LLM_INC=(-I"$M/claw_endpoint/include" -I"$M/claw_utils/include" -I"$M/claw_http/include" -I"$M/claw_core/src")
LLM_SRC=("$M/claw_endpoint/src/claw_endpoint.c" "$M/claw_endpoint/src/claw_endpoint_static.c"
         "$M/claw_utils/src/claw_utils_string.c" "$M/claw_http/src/claw_http.c"
         "$M/claw_core/src/llm/claw_llm_runtime.c" "$M/claw_core/src/llm/claw_llm_http_transport.c"
         $M/claw_core/src/llm/backends/*.c)
# ESP_ERR_INVALID_CRC is used by ir_protocol.c but missing from the test_host esp_err.h stub (ESP-IDF value).
IR_INC=(-DESP_ERR_INVALID_CRC=0x109 -I"$IR/src/core" -I"$IR/src/json")
IR_SRC=($IR/src/json/*.c $IR/src/core/*.c)
LIBS=("$CJSON_DIR/lib/libcjson.a" -lm)
# Modules that need FreeRTOS/ESP-IDF beyond the test_host stubs use mayhem/host/include (a superset)
# plus mayhem/host/*.c (single-threaded FreeRTOS shim, agent-manager/claw_task stand-ins).
HOST=(-std=gnu11 -include "$T/include/host_compat.h" -Imayhem/host/include -I"$CJSON_DIR/include"
      -I"$M/claw_core/include" -I"$M/claw_core/src")
for d in "$M"/*/include; do HOST+=(-I"$d"); done
HOST_SRC=(mayhem/host/host_freertos.c mayhem/host/claw_stubs.c)
ROUTER_SRC=("$M/claw_event_router/src/claw_event_router.c" "$M/claw_event_router/src/claw_event.c"
            "$M/claw_cap/src/claw_cap.c" "$M/claw_manager/src/claw_session_mgr.c"
            "$M/claw_manager/src/claw_session_catalog.c")
SCHED=components/claw_capabilities/cap_scheduler
SCHED_SRC=("$SCHED/src/cap_scheduler.c" "$SCHED/src/cap_scheduler_parser.c" "$SCHED/src/cap_scheduler_store.c"
           "$M/claw_cap/src/claw_cap.c")
MEMORY_SRC=($M/claw_memory/src/*.c "$M/claw_cap/src/claw_cap.c" mayhem/host/memory_stubs.c)

FUZZ_FLAGS=($SANITIZER_FLAGS $DEBUG_FLAGS)
$CXX ${FUZZ_FLAGS[@]} -c mayhem/lsan_off.cc -o "$OUT/lsan_off.o"
$CC ${FUZZ_FLAGS[@]} -c "$STANDALONE_FUZZ_MAIN" -o "$OUT/standalone_main.o"

# link_fuzzer <name> <cflags/sources...>: the libFuzzer binary and its -standalone reproducer.
# The caller passes the include set (COMMON for the test_host stubs, HOST for mayhem/host).
link_fuzzer() {
  local name="$1"; shift
  $CC ${FUZZ_FLAGS[@]} $LIB_FUZZING_ENGINE "$@" "$OUT/lsan_off.o" "${LIBS[@]}" -o "$SRC/$name"
  $CC ${FUZZ_FLAGS[@]} "$@" "$OUT/standalone_main.o" "$OUT/lsan_off.o" "${LIBS[@]}" -o "$SRC/$name-standalone"
}

pids=()
for b in openai_compatible openai_responses anthropic_compatible; do
  name="fuzz_llm_${b%_compatible}"
  [ "$b" = openai_compatible ] && name=fuzz_llm_openai_compatible
  link_fuzzer "$name" "${COMMON[@]}" -DFUZZ_BACKEND="\"$b\"" "${LLM_INC[@]}" mayhem/harnesses/fuzz_llm_response.c "${LLM_SRC[@]}" &
  pids+=($!)
done
link_fuzzer fuzz_ir_protocol "${COMMON[@]}" "${IR_INC[@]}" mayhem/harnesses/fuzz_ir_protocol.c "${IR_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_event_router "${HOST[@]}" mayhem/harnesses/fuzz_event_router.c "${ROUTER_SRC[@]}" "${HOST_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_memory_records "${HOST[@]}" -I"$M/claw_endpoint/include" mayhem/harnesses/fuzz_memory_records.c "${MEMORY_SRC[@]}" "${HOST_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_memory_session "${HOST[@]}" -I"$M/claw_endpoint/include" mayhem/harnesses/fuzz_memory_session.c "${MEMORY_SRC[@]}" "${HOST_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_cap_memory "${HOST[@]}" -I"$M/claw_endpoint/include" mayhem/harnesses/fuzz_cap_memory.c "${MEMORY_SRC[@]}" "${HOST_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_scheduler "${HOST[@]}" -I"$SCHED/include" mayhem/harnesses/fuzz_scheduler.c "${SCHED_SRC[@]}" "${HOST_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_skill_registry "${HOST[@]}" mayhem/harnesses/fuzz_skill_registry.c "$M/claw_skill/src/claw_skill.c" \
    "$M/claw_utils/src/claw_utils_file.c" mayhem/host/host_freertos.c &
pids+=($!)
CAPS=components/claw_capabilities
link_fuzzer fuzz_cap_router_mgr "${HOST[@]}" -I"$CAPS/cap_router_mgr/include" mayhem/harnesses/fuzz_cap_router_mgr.c \
    "$CAPS/cap_router_mgr/src/cap_router_mgr.c" "${ROUTER_SRC[@]}" "${HOST_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_cap_skill_mgr "${HOST[@]}" -I"$CAPS/cap_skill_mgr/include" mayhem/harnesses/fuzz_cap_skill_mgr.c \
    "$CAPS/cap_skill_mgr/src/cap_skill_mgr.c" "$M/claw_skill/src/claw_skill.c" "$M/claw_utils/src/claw_utils_file.c" \
    "$M/claw_cap/src/claw_cap.c" "${HOST_SRC[@]}" &
pids+=($!)
link_fuzzer fuzz_session_mgr "${HOST[@]}" mayhem/harnesses/fuzz_session_mgr.c "$M/claw_manager/src/claw_session_mgr.c" \
    "$M/claw_manager/src/claw_session_catalog.c" mayhem/host/host_freertos.c &
pids+=($!)
IM=$CAPS/cap_im_platform
link_fuzzer fuzz_im_telegram "${HOST[@]}" -Imayhem/host/http_include -I"$IM/include" mayhem/harnesses/fuzz_im_telegram.c \
    "$IM/src/cap_im_tg.c" "$IM/src/cap_im_attachment.c" "$M/claw_utils/src/claw_utils_string.c" \
    "$M/claw_cap/src/claw_cap.c" "${HOST_SRC[@]}" &
pids+=($!)
for p in "${pids[@]}"; do wait "$p"; done

# Test suite, with normal flags: upstream's own host regression test (the run_tests.py build) and
# a known-answer check of the IR protocol encoder over the bundled protocols.
$CC -O1 -g $COVERAGE_FLAGS "${COMMON[@]}" -Wno-unused-parameter "${LLM_INC[@]}" "$T/test_endpoint.c" "${LLM_SRC[@]}" \
    "${LIBS[@]}" -o "$OUT/test_endpoint"
$CC -O1 -g $COVERAGE_FLAGS "${COMMON[@]}" "${IR_INC[@]}" mayhem/harnesses/ir_selftest.c "${IR_SRC[@]}" \
    "${LIBS[@]}" -o "$OUT/ir_selftest"
echo "build.sh: done"

#!/usr/bin/env python3
"""Self-check for retarget_runtime.retarget(): run with `python3 projects/acwii/test_retarget_runtime.py`."""
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from retarget_runtime import retarget  # noqa: E402

ADDRS = {"801a65ac": "803808a0", "8055531c": "-", "801a00e0": "8037aec8"}

src = "\n".join([
    "PPC_NATIVE_OVERRIDE(801A65AC, OS__DisableInterrupts_801a65ac, int32_t, (), ());",
    "REGISTER_NATIVE_FUNCTION_AS(0x8055531C, StaticRProlog, \"StaticRProlog\");",
    "GX_FATAL_STUB(8016b49c, \"x\") PPC_NATIVE_OVERRIDE_VOID(8016b49c, gx_stub_8016b49c, (CpuContext* ctx), (ctx));",
    "extern \"C\" void func_801A00E0(CpuContext* ctx); InvokeIndirectCpu(0x801a00e0u, ctx);",
    "#define PPC_NATIVE_OVERRIDE(addr_hex, name) func_##addr_hex",
    "// PPC_NATIVE_OVERRIDE(801A65AC, commented, out);",
    "GX_FATAL_STUB(801a00e0, \"x\") PPC_NATIVE_OVERRIDE_VOID(801a00e0, gx_stub_801a00e0, (CpuContext* ctx), (ctx));",
])
stats = collections.Counter()
out = retarget(src, ADDRS, stats).split("\n")

assert out[0] == "PPC_NATIVE_OVERRIDE(803808A0, OS__DisableInterrupts_801a65ac, int32_t, (), ());", out[0]
assert out[1] == "/* acwii: MKW hook 0x8055531c removed (not in City Folk) */", out[1]
assert out[2].count("removed (no City Folk address yet)") == 2 and "gx_stub" not in out[2], out[2]
assert out[3] == "extern \"C\" void func_8037AEC8(CpuContext* ctx); InvokeIndirectCpu(0x8037aec8u, ctx);", out[3]
assert out[4] == "#define PPC_NATIVE_OVERRIDE(addr_hex, name) func_##addr_hex", out[4]
assert out[5] == "// PPC_NATIVE_OVERRIDE(801A65AC, commented, out);", out[5]
assert out[6] == "GX_FATAL_STUB(8037aec8, \"x\") PPC_NATIVE_OVERRIDE_VOID(8037aec8, gx_stub_8037aec8, (CpuContext* ctx), (ctx));", out[6]
assert stats["hooks_mapped"] == 3 and stats["hooks_removed"] == 3, stats
print("retarget_runtime self-check passed")

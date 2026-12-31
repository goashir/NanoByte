"""Windows-only, synthetic JS comparison. No page code or network access.
python -m pip install --only-binary=:all: --target build/js-probes quickjs-ng==0.18.0.2 mini-racer==0.14.1
python tests/js_probe.py
"""
import ctypes
import json
from pathlib import Path
import statistics
import subprocess
import sys
import time

deps = Path(__file__).resolve().parents[1] / "build/js-probes"
engines = ("quickjs", "v8")


def private_bytes():
    # PROCESS_MEMORY_COUNTERS_EX has two DWORDs followed by nine SIZE_Ts.
    counters = ctypes.create_string_buffer(8 + 9 * ctypes.sizeof(ctypes.c_size_t))
    if not ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(-1), counters, len(counters)):
        raise ctypes.WinError()
    return ctypes.c_size_t.from_buffer(counters, len(counters) - ctypes.sizeof(ctypes.c_size_t)).value


def probe(name):
    sys.path.insert(0, str(deps))
    baseline = private_bytes()
    start = time.perf_counter()
    if name == "quickjs":
        from quickjs import Context
        engine = Context()
        binary = deps / "_quickjs.pyd"
    else:
        from py_mini_racer import MiniRacer
        engine = MiniRacer()
        binary = next((deps / "py_mini_racer").rglob("*.dll"))
    if engine.eval("1+1") != 2:
        raise ValueError(name)
    init = time.perf_counter() - start
    checks = [
        "({a:42})?.a === 42", "typeof Promise.allSettled === 'function'",
        "typeof WeakRef === 'function'", "42n * 2n === 84n",
        "typeof Intl !== 'undefined'", "typeof WebAssembly !== 'undefined'",
        "[3,1].toSorted()[0]===1", "typeof structuredClone === 'function'"
    ]
    failed = []
    for check in checks:
        try:
            if engine.eval(check):
                continue
        except Exception:
            pass
        failed.append(check)
    engine.eval("""function run(){
        const rows=Array.from({length:10000},(_,i)=>({id:i,name:'item'+i}));
        return JSON.parse(JSON.stringify(rows)).filter(x=>x.id%2).reduce((s,x)=>s+x.id,0);
    }""")
    times = []
    for _ in range(9):
        start = time.perf_counter()
        if engine.eval("run()") != 25000000:
            raise ValueError("wrong checksum")
        times.append((time.perf_counter()-start)*1000)
    return dict(binary_bytes=binary.stat().st_size, private_delta=private_bytes()-baseline,
                startup_ms=init*1000, workload_ms=statistics.median(times), missing=failed)


if __name__ == "__main__":
    if len(sys.argv) == 2 and sys.argv[1] in engines:
        print(json.dumps(probe(sys.argv[1])))
    else:
        results = {name: [] for name in engines}
        for _ in range(3):
            for name in engines:
                results[name].append(json.loads(subprocess.check_output(
                    [sys.executable, "-I", __file__, name], timeout=30)))
        (deps.parent / "js-probe.json").write_text(json.dumps(results, indent=2))
        for name, rows in results.items():
            print(name, {k: statistics.median(r[k] for r in rows) for k in rows[0] if k != "missing"},
                  rows[0]["missing"])

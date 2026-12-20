"""Builds luau_bench.exe against an engine build tree's objects.

usage: python -I build.py <engine build dir> <Luau source dir> <out exe>
(MinGW g++ on PATH; Tilky_Engine built in the first, Luau in <Luau>/build-rel.
README.md has the whole recipe.)
"""
import os
import re
import subprocess
import sys

build, luau, out = (os.path.abspath(a).replace("\\", "/") for a in sys.argv[1:4])
here = os.path.dirname(os.path.abspath(__file__)).replace("\\", "/")
os.chdir(build)
text = open("build.ninja", encoding="utf-8").read()


def var(block, name):
    found = re.search(r"^  " + name + r" = (.*)$", block, re.M)
    return found.group(1) if found else ""


entry = text[text.index("build CMakeFiles/Tilky_Engine.dir/Generated/TilkyUnifiedEntry.generated.cpp.obj:"):]
flags = re.sub(r"-include \S+", "", var(entry, "FLAGS")).replace("-fpch-preprocess", "").replace("-Winvalid-pch", "")
base = f'g++ {flags} {var(entry, "DEFINES")}'
includes = var(entry, "INCLUDES")
# Luau first, for this file only: both Luas call their header lua.h.
luau_includes = " ".join(f'-I"{luau}/{d}/include"' for d in ("VM", "Compiler", "CodeGen", "Common"))

units = [(f"{here}/LuauHost.cpp", f"{out}.host.o", f"{luau_includes} {includes}"),
         (f"{here}/Bench.cpp", f"{out}.main.o", includes)]
for source, obj, paths in units:
    print("compiling", source, flush=True)
    if subprocess.run(f'{base} -Wa,-mbig-obj {paths} -c "{source}" -o "{obj}"', shell=True).returncode:
        sys.exit("compile failed: " + source)

exe = text[text.index("build Tilky_Engine.exe:"):]
objs = [o.replace("$ ", " ").replace("$:", ":") for o in re.findall(r"(CMakeFiles/(?:[^ $]|\$ |\$:)+?\.obj)", exe.split("\n")[0])]
objs = [o for o in objs if "TilkyUnifiedEntry" not in o]
with open(out + ".rsp", "w", encoding="utf-8") as f:
    f.writelines(f'"{obj}"\n' for _, obj, _ in units)
    f.writelines(f'"{o}"\n' for o in objs)
    f.writelines(f'"{luau}/build-rel/libLuau.{lib}.a"\n' for lib in ("CodeGen", "VM", "Compiler", "Bytecode", "Ast", "Common"))
    f.write(var(exe, "LINK_LIBRARIES").replace("\\", "/") + "\n")

print("linking", flush=True)
if subprocess.run(f'g++ -fuse-ld=lld -B"{build}/LldWrapper/" {var(exe, "LINK_FLAGS")} @"{out}.rsp" -o "{out}"', shell=True).returncode:
    sys.exit("link failed")
print("built", out)

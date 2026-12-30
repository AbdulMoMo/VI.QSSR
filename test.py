"""Offline checks after building. No console connection."""
import argparse
from pathlib import Path
import os
import subprocess
import sys

ROOT=Path(__file__).resolve().parent
OBJ=ROOT/"src/obj"
BUILD="01.003.001"


def run(*cmd):
    subprocess.run(cmd,check=True,cwd=ROOT)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--leonida",type=Path,help="optional Leonida Enhanced 3.3 checkout for shared menu tests")
    parser.add_argument("--reference",type=Path,help="optional tested PSML PRX for the disk metadata test")
    args=parser.parse_args()
    generated=OBJ/BUILD
    if not (generated/"qssr_code.h").exists():
        parser.error("Run build.py first")
    live="QS_BUILT_LIVE_INPUT 1" in (generated/"qssr_code.h").read_text()

    def check(name,*extra,arguments=()):
        out=OBJ/(name+(".exe" if os.name=="nt" else ""))
        run(os.environ.get("QSSR_HOST_CLANG","clang"),"-m64","-std=c11","-D_CRT_SECURE_NO_WARNINGS",
            "-Isrc","-I",ROOT/"src/game"/BUILD,"-I",generated,"-Wall","-Wextra","-Werror",
            "-Wno-unused-function",*extra,ROOT/"tests"/(name+".c"),"-o",out)
        run(out,*arguments)

    macros=["-DVI_QSSR_LIVE_INPUT"] if live else []
    ssl=ROOT/"third_party/bearssl"
    check("test_module",*macros,"-I",ssl/"inc","-I",ssl/"src",ssl/"src/hash/sha2small.c",
          ssl/"src/codec/dec32be.c",ssl/"src/codec/enc32be.c",
          arguments=[args.reference.resolve()] if args.reference else [])
    check("test_host",*macros)
    # The mock combines two separately compiled translation units.
    check("test_renderer","-Wno-ignored-attributes",*macros)
    check("test_menu")
    if args.leonida:
        src=args.leonida.resolve()/"src"
        check("test_menu","-DLE_FIXTURE","-I",src/"game"/BUILD,"-I",src)
    run(sys.executable,"-B","tests/test_pages.py",*(["--shared"] if args.leonida else []))
    run(sys.executable,"-B","tests/test_abi.py")


if __name__=="__main__":
    main()

here=$(realpath .)
export PATH="$here/tools/gnu/bin:$here/myriscv/tools/llvm/bin:$PATH"
clang="$(make -s -C "$here"/tools print-clang)"

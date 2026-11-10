stdbuf -oL bin/champsim_simple_bp --warmup-instructions 2000000 --simulation-instructions 100000000 traces/shell_sort.champsimtrace.xz | tee work_dirs/simple_bp-shell_sort.txt
stdbuf -oL bin/champsim_simple_bp --warmup-instructions 2000000 --simulation-instructions 100000000 traces/spfa.champsimtrace.xz | tee work_dirs/simple_bp-spfa.txt


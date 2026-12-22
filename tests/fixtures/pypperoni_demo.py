# Fixture compiled by tools/pypperoni.py into build/script_fixture.pyce for
# the host tests. Keep this file compatible with the restricted builtins
# table in src/pyscript.c (no imports, no file I/O).

def blob_add(a, b):
    return a + b

def blob_sum_squares(n):
    total = 0
    for i in range(int(n)):
        total += i * i
    return total

blob_precomputed = blob_sum_squares(5)

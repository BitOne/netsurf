"""Copy the lock class of mozjemalloc with a short way for free locks.

usage: fast-mutex.py Mutex.h NEW_FILE

The lock of musl is a number: 0 is free, EBUSY is taken, and the highest bit
is set when a thread waits. A thread that wakes up and takes the lock clears
that bit while others may still wait, so the number of waiting threads, which
comes next, counts too. A free lock is taken without a call, and given back
without one if no thread waits. The rest is left to musl.
"""
import sys

PLACE = "reinterpret_cast<volatile int*>(&mMutex) + 1"
WAITING = "reinterpret_cast<volatile int*>(&mMutex)[2]"
CHANGES = {
    "    pthread_mutex_lock(&mMutex);\n":
        f"    if (!__sync_bool_compare_and_swap({PLACE}, 0, 16))\n"
        "      pthread_mutex_lock(&mMutex);\n",
    "    pthread_mutex_unlock(&mMutex);\n":
        f"    if ({WAITING} != 0 ||\n"
        f"        !__sync_bool_compare_and_swap({PLACE}, 16, 0))\n"
        "      pthread_mutex_unlock(&mMutex);\n",
}

with open(sys.argv[1]) as source:
    text = source.read()
for old, new in CHANGES.items():
    if text.count(old) != 1:
        raise SystemExit("unexpected text in " + sys.argv[1])
    text = text.replace(old, new)
with open(sys.argv[2], "w") as target:
    target.write(text)

# The processor that the program is made for, read by the other scripts.
# TARGET_CPU is a name that gcc, Rust and FFmpeg know, such as pentium-m. Without
# it the program is for all x86 processors with SSE2.
if [ -n "$TARGET_CPU" ]; then
	MARCH="-march=$TARGET_CPU"
	CPU_NAME=$TARGET_CPU
else
	MARCH="-march=pentium4 -mtune=generic"
	CPU_NAME=pentium4
fi

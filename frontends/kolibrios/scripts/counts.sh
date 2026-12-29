#!/bin/sh
# Keep the counts of what runs, which the compiler uses to order the code.
# Usage: counts.sh pack|unpack
# "pack" puts those of build/native/profile (engine) and build/fast/profile
# (browser part) into counts. "unpack" does the opposite when the
# folders do not exist yet. The names of the files hold the folder of the
# project, so it is replaced. Counts whose name gets too long are left out, which
# only makes that code a little slower.
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
C=$P/counts
name=$(echo "$P" | tr / '#')
mkdir -p "$C"
for part in native fast; do
	D=$P/build/$part/profile
	case $1 in
	pack)
		tar -C "$D" --exclude ./home --sort=name --mtime=@0 --owner=0 --group=0 \
			--transform "s|^\./$name#|./@|" -cJf "$C/$part.tar.xz" . ;;
	unpack)
		[ -d "$D" ] && continue
		mkdir -p "$D"
		tar -C "$D" --transform "s|^\./@|./$name#|" -xJf "$C/$part.tar.xz" ||
			echo "Some counts are left out, the folder name is too long" ;;
	*)
		echo "Usage: counts.sh pack|unpack"
		exit 1 ;;
	esac
done

#!/bin/bash -e

. ../../include/path.sh

build=_build$ndk_suffix

if [ "$1" == "build" ]; then
	true
elif [ "$1" == "clean" ]; then
	rm -rf $build
	exit 0
else
	exit 255
fi

unset CC CXX # meson wants these unset

meson setup $build --cross-file "$prefix_dir"/crossfile.txt \
	--default-library shared \
	-Diconv=disabled -Dlua=disabled -Dlibcurl=enabled \
	-Dlibmpv=true -Dcplayer=false \
	-Dmanpage-build=disabled \
	-Dgl=disabled -Dplain-gl=disabled -Degl-android=disabled \
	-Dvulkan=disabled -Dandroid-media-ndk=disabled \
	-Djavascript=disabled -Dlibarchive=disabled \
	-Dlibbluray=disabled -Ddvdnav=disabled -Dcdda=disabled \
	-Duchardet=disabled -Dzimg=disabled -Dvapoursynth=disabled \
	-Daaudio=enabled -Dopensles=enabled

ninja -C $build -j$cores
if [ -f $build/libmpv.a ]; then
	echo >&2 "Meson fucked up, forcing rebuild."
	$0 clean
	exec $0 build
fi
DESTDIR="$prefix_dir" ninja -C $build install

#!/bin/bash -e

. ../../include/path.sh

if [ "$1" == "build" ]; then
	true
elif [ "$1" == "clean" ]; then
	rm -rf _build$ndk_suffix
	exit 0
else
	exit 255
fi

if ! grep -q 'ff_id3v2_read(s, ID3v2_DEFAULT_MAGIC' libavformat/ape.c; then
	patch -p1 < ../../patches/ffmpeg/ape-skip-leading-id3v2.patch
fi

mkdir -p _build$ndk_suffix
cd _build$ndk_suffix

cpu=armv7-a
[[ "$ndk_triple" == "aarch64"* ]] && cpu=armv8-a
[[ "$ndk_triple" == "x86_64"* ]] && cpu=generic
[[ "$ndk_triple" == "i686"* ]] && cpu="i686 --disable-asm"

cpuflags=
[[ "$ndk_triple" == "arm"* ]] && cpuflags="$cpuflags -mfpu=neon -mcpu=cortex-a8"

args=(
	--target-os=android --enable-cross-compile
	--cross-prefix=$ndk_triple- --cc=$CC --pkg-config=pkg-config --nm=llvm-nm
	--arch=${ndk_triple%%-*} --cpu=$cpu
	--extra-cflags="-I$prefix_dir/include $cpuflags" --extra-ldflags="-L$prefix_dir/lib"

	--enable-{jni,mbedtls} --disable-vulkan
	--disable-static --enable-shared --enable-{gpl,version3}
	--enable-small

	# disable unneeded parts
	--disable-{stripping,doc,programs,debug}
	--disable-{muxers,encoders,devices,avdevice,hwaccels,bsfs}

	# 仅保留本地与 HTTP/HTTPS 音频流所需协议
	--disable-protocols
	--enable-protocol=file,http,https,httpproxy,tcp,tls,async,cache,crypto

	--disable-decoders
	--enable-decoder=aac*
	--enable-decoder=ac3*
	--enable-decoder=adpcm*
	--enable-decoder=alac*
	--enable-decoder=amr*
	--enable-decoder=ape
	--enable-decoder=cook
	--enable-decoder=dca
	--enable-decoder=dolby_e
	--enable-decoder=eac3*
	--enable-decoder=flac
	--enable-decoder=mlp
	--enable-decoder=mp1*
	--enable-decoder=mp2*
	--enable-decoder=mp3*
	--enable-decoder=opus
	--enable-decoder=pcm*
	--enable-decoder=sonic
	--enable-decoder=truehd
	--enable-decoder=tta
	--enable-decoder=vorbis
	--enable-decoder=wavpack
	--enable-decoder=wma*
	--enable-decoder=dsd*
	# DFF may carry DST-compressed DSD streams, not only raw DSD.
	--enable-decoder=dst

	--disable-demuxers
	--enable-demuxer=aac
	--enable-demuxer=ac3
	--enable-demuxer=aiff
	--enable-demuxer=amr
	--enable-demuxer=ape
	--enable-demuxer=asf
	--enable-demuxer=caf
	--enable-demuxer=dts
	--enable-demuxer=dtshd
	--enable-demuxer=eac3
	--enable-demuxer=flac
	# iff handles DSDIFF (.dff) containers as well
	--enable-demuxer=iff
	--enable-demuxer=loas
	--enable-demuxer=matroska
	--enable-demuxer=mov
	--enable-demuxer=mp3
	--enable-demuxer=ogg
	--enable-demuxer=truehd
	--enable-demuxer=tta
	--enable-demuxer=wav
	--enable-demuxer=wavpack
	--enable-demuxer=dsf

	# 仅保留音频解析器（白名单）
	--disable-parsers
	--enable-parser=aac,aac_latm,ac3,amr,cook,dca,dolby_e,flac,mpegaudio,opus,sbc,tak,vorbis

  --disable-filters
  --enable-filter=aformat
  --enable-filter=amix
  --enable-filter=anull
  --enable-filter=aresample
  --enable-filter=areverse
  --enable-filter=asetrate
  --enable-filter=atempo
  --enable-filter=atrim
  --enable-filter=equalizer
  --enable-filter=firequalizer
  --enable-filter=pan
  --enable-filter=superequalizer
  --enable-filter=volume
)
../configure "${args[@]}"

make -j$cores
make DESTDIR="$prefix_dir" install

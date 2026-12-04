#!/bin/sh
# Builds macid: a universal i386 + x86_64 binary with a Mac OS X 10.6 minimum version.
# Needs Xcode with the MacOSX10.6 SDK installed.
set -e
cd "$(dirname "$0")"
SDK="$(xcode-select -p)/Platforms/MacOSX.platform/Developer/SDKs/MacOSX10.6.sdk"
exec xcrun clang -arch i386 -arch x86_64 -mmacosx-version-min=10.6 -isysroot "$SDK" \
  -O2 -Wall -IMacSerial -o macid macid.c MacSerial/UserPseudoRandom.c \
  -framework CoreFoundation -framework IOKit -framework CoreServices -Wl,-U,_arc4random_uniform

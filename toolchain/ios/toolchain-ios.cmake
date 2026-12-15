# iOS (arm64): Apple clang and the iOS SDK, everything linked statically into an .app (toolchain/ios/build-deps.sh).
#   toolchain/ios/build-deps.sh iphoneos
#   cmake -G Ninja -B build/ios -DCMAKE_TOOLCHAIN_FILE=toolchain/ios/toolchain-ios.cmake
#   ninja -C build/ios        (build/ios/Oblivion.app, unsigned; toolchain/ios/package.sh makes the .ipa)
# -DVIBLIVION_IOS_SDK=iphonesimulator builds for the Simulator on an Apple silicon Mac.
set(VIBLIVION_IOS_SDK iphoneos CACHE STRING "iphoneos or iphonesimulator")
set(CMAKE_SYSTEM_NAME iOS)
set(CMAKE_SYSTEM_PROCESSOR arm64)
set(CMAKE_OSX_SYSROOT ${VIBLIVION_IOS_SDK})
set(CMAKE_OSX_ARCHITECTURES arm64)
set(CMAKE_OSX_DEPLOYMENT_TARGET 16.3)   # std::format (OBSE), as macOS needs 13.3
# Signing happens when the app is installed (with the player's own Apple ID), not here.
set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO)

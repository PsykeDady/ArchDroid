#!/usr/bin/env bash
# Source this file; paths are resolved independently of the caller's cwd.
ARCHDROID_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export JAVA_HOME="$ARCHDROID_ROOT/.toolchain/jdk"
export ANDROID_HOME="$ARCHDROID_ROOT/.toolchain/android-sdk"
export ANDROID_SDK_ROOT="$ANDROID_HOME"
export GRADLE_USER_HOME="$ARCHDROID_ROOT/.toolchain/gradle-cache"
export ANDROID_USER_HOME="$ARCHDROID_ROOT/.toolchain/android-user"
export PATH="$JAVA_HOME/bin:$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools:$PATH"

#!/bin/sh
set -eu
mkdir -p build
cd build
while read -r sum file; do
    lang=${file%%-*}
    rev=${file#*-}
    url="https://codeload.github.com/tree-sitter/tree-sitter-$lang/tar.gz/${rev%.tar.gz}"
    if [ "$file" = runtime.tar.gz ]; then
        lang=runtime
        url=https://codeload.github.com/tree-sitter/tree-sitter/tar.gz/refs/tags/v0.20.8
    fi
    if [ ! -f "$file" ]; then
        curl --proto '=https' -fsSL --retry 3 "$url" -o "$file.tmp"
        mv "$file.tmp" "$file"
    fi
    echo "$sum  $file" | sha256sum -c -
    mkdir -p "$lang"
    tar -xzf "$file" -C "$lang" --strip-components=1
done < ../archives.sha256
touch deps

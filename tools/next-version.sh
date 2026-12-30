#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# The version a release is to have.   usage: tools/next-version.sh <major|minor|build> [exact version]
# Releases are tagged vMAJOR.MINOR.BUILD. The first one, with no tag yet, is what the VERSION file names.
set -e
bump=$1
typed=${2:-}
last=$(git tag --list 'v[0-9]*' --sort=-v:refname | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' | head -1 || true)
if [ -n "$typed" ]; then
    v=${typed#v}
elif [ -z "$last" ]; then
    v=$(tr -d ' \r\n' < VERSION)
else
    IFS=. read -r major minor build <<< "${last#v}"
    case $bump in
        major) major=$((major + 1)); minor=0; build=0 ;;
        minor) minor=$((minor + 1)); build=0 ;;
        build) build=$((build + 1)) ;;
        *) echo "bump major, minor or build, not '$bump'" >&2; exit 1 ;;
    esac
    v=$major.$minor.$build
fi
echo "$v" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.]+)?$' || { echo "not a version: $v" >&2; exit 1; }
if git rev-parse -q --verify "refs/tags/v$v" > /dev/null; then echo "v$v is released already" >&2; exit 1; fi
echo "$v"

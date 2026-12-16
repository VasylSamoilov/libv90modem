#!/bin/sh
# CI only: apt-get install the packages named, on a GitHub-hosted Ubuntu
# runner. The runner image lists Microsoft's apt repository, which nothing
# here uses; it answered 403 and failed apt-get update before any build
# (main run 49712956822, armv7hf share 3, 2026-12-16). So its lists go first,
# and the update gets three tries.
set -e
sudo find /etc/apt/sources.list.d -maxdepth 1 -name 'microsoft*' -delete
n=1
until sudo apt-get update; do
    [ "$n" -ge 3 ] && exit 1
    n=$((n + 1))
    sleep 15
done
sudo apt-get install -y "$@"

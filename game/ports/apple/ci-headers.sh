#!/bin/bash
# Only fetch the seven validated build inputs into a disposable runner directory.
# Keep the external SDK out of the source tree, caches and packaged artifacts.
set -euo pipefail
dest=${1:?Usage: ci-headers.sh TEMP_INCLUDE_DIR}
revision=2d89df64a7d03122f6c419d91bad2fdfd496c54e
base="https://raw.githubusercontent.com/sigmaco/rwsdk-v3.7.0.2/$revision/rwsdk/include/null"
mkdir -p "$dest"
cd "$dest"
while read -r hash file; do
    curl -fsSL --retry 3 --max-time 60 "$base/$file" -o "$file"
    printf '%s  %s\n' "$hash" "$file" | shasum -a 256 -c -
done <<'CHECKSUMS'
2693a101a0dd12d09ad15286ea107c6ddaca644d5f4e1d8315d613941ccb1cb1  errcom.def
ef00b6072a818a2275f40e81dff456b0025f0226eabc87c15c01fb3d09a0e167  errcore.def
574ffa7de715ad7132bea090249506f897551ec86f390744fca8b24a887c852f  rtintsec.h
591ff69eb7c4dc2c1a84d1b570cf47f5cb73dd3bff646e84d3d3e843bcc877d7  rtintsec.rpe
2579e4aee314fc9eed7fb43cbd8f1376b3deb678c7f798a943e6f24b6cda2759  rwcore.h
3ab1dd631d3dc82db8f945208a0a2a333a81b79108d37c04d7091844931c6528  rwplcore.h
bfb6beabca05be2969782a0f248150081a5020b3fcdb6ce89babe769c0ca3d1d  rwversion.h
CHECKSUMS

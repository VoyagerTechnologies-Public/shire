#!/usr/bin/env bash
# Confirm that SHIRE container images can be pulled anonymously, with no
# registry login, and that each one carries the documented platforms.
#
# Usage: check-public-images.sh [--pull] [IMAGE...]
#   With no images, the five public SHIRE dependency images are checked.
#   By default only the manifests are read, which proves anonymous access and
#   the platforms without changing local images. "make container" builds
#   images under these same names, and a pull would replace those local tags.
#   --pull also pulls each image, the strict check for a release machine.
#   Set CHECK_PLATFORMS to a space-separated list to change the required
#   platforms (default: "linux/amd64 linux/arm64").
#
# Every check runs with an empty, throwaway Docker configuration, so stored
# credentials on this host cannot hide a package that is still private.
set -euo pipefail

DEFAULT_IMAGES=(
    ghcr.io/voyagertechnologies-public/shire-base:0.0.1
    ghcr.io/voyagertechnologies-public/shire-native-runtime:0.0.1
    ghcr.io/voyagertechnologies-public/shire-viewer-base:0.0.1
    ghcr.io/voyagertechnologies-public/shire-yamcs:0.0.1
    ghcr.io/voyagertechnologies-public/shire-yamcs-runtime:0.0.1
)
read -r -a PLATFORMS <<< "${CHECK_PLATFORMS:-linux/amd64 linux/arm64}"

usage() {
    echo "usage: $0 [--pull] [IMAGE...]" >&2
    exit 2
}

pull=0
case "${1:-}" in
    -h|--help) usage ;;
    --pull) pull=1; shift ;;
esac

command -v docker >/dev/null 2>&1 || { echo "Error: docker is not installed or not in PATH." >&2; exit 1; }

if [[ $# -gt 0 ]]; then
    images=("$@")
else
    images=("${DEFAULT_IMAGES[@]}")
fi

docker_config=$(mktemp -d)
trap 'rm -rf "$docker_config"' EXIT

failures=0
for image in "${images[@]}"; do
    echo "==> $image"

    if [[ $pull -eq 1 ]]; then
        if ! docker --config "$docker_config" pull --quiet "$image" >/dev/null 2>"$docker_config/pull.err"; then
            echo "FAIL: $image is not anonymously pullable (is the package public?)" >&2
            sed 's/^/      /' "$docker_config/pull.err" >&2
            failures=$((failures + 1))
            continue
        fi
    fi

    if ! manifest=$(docker --config "$docker_config" buildx imagetools inspect "$image" 2>&1); then
        echo "FAIL: $image is not anonymously readable (is the package public, and does the tag exist?)" >&2
        echo "$manifest" | sed 's/^/      /' >&2
        failures=$((failures + 1))
        continue
    fi

    missing=()
    for platform in "${PLATFORMS[@]}"; do
        grep -Eq "^[[:space:]]*Platform:[[:space:]]+${platform}$" <<< "$manifest" || missing+=("$platform")
    done
    if [[ ${#missing[@]} -gt 0 ]]; then
        echo "FAIL: $image is missing platform(s): ${missing[*]}" >&2
        failures=$((failures + 1))
        continue
    fi

    echo "ok: anonymous access$([[ $pull -eq 1 ]] && echo ' and pull'); platforms: ${PLATFORMS[*]}"
done

if [[ $failures -gt 0 ]]; then
    echo "$failures of ${#images[@]} image(s) failed the anonymous access check." >&2
    exit 1
fi
echo "All ${#images[@]} image(s) are anonymously accessible."

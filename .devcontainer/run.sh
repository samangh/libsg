#!/usr/bin/env bash
#
# Build (if needed) and enter the libsg development container.
#
#   ./.devcontainer/run.sh <dir>                  # interactive shell
#   ./.devcontainer/run.sh <dir> claude           # Claude Code, normal permissions
#   ./.devcontainer/run.sh <dir> auto             # Claude Code, --dangerously-skip-permissions
#   ./.devcontainer/run.sh <dir> <any command>    # run a one-off command
#
# <dir> is the libsg checkout to mount at /workspace.
#
# Environment overrides: IMAGE, CPM_CACHE, REBUILD=1, KEEP (see below),
# GH_TOKEN_CLAUDE (optional; passed into the container as GH_TOKEN)

set -euo pipefail

IMAGE=${IMAGE:-libsg-dev}
DEVCONTAINER_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)

if ! [[ $# -ge 1 ]]; then
	echo "Mounts the given path and opens in a docker image."
	echo "Syntax: $0 path-to-libsg-folder <optional commands>"
    echo
	exit 1
fi

# Docker treats a bare name (e.g. `myproject`) as a named volume rather
# than a bind mount, so always pass an absolute path.
if [[ ! -d $1 ]]; then
    echo "Not a directory: $1"
    exit 1
fi
DIR="$(realpath "$1")"

# Extra arguments for `docker run`, assembled below.
ARGS=()

# With KEEP set, the container's filesystem is committed back to an image when
# the command exits:
#
#   - A clean exit commits and then removes the container. A non-zero exit
#     saves nothing and leaves the container in place.
#   - KEEP=1 updates `$IMAGE` (libsg-dev:latest by default), the image this
#     script builds and runs, so that the next run starts from where you left
#     off. REBUILD=1 throws that away again.
#   - KEEP=sometag writes `libsg-dev:sometag` and leaves latest untouched.
#   - KEEP=repo/name:tag is passed to `docker commit` verbatim.
#
if [[ -n ${KEEP:-} ]]; then
    # Strip any tag from IMAGE, but not a registry port (`host:5000/name`).
    IMAGE_REPO=$IMAGE
    [[ ${IMAGE##*:} != */* ]] && IMAGE_REPO=${IMAGE%:*}

    case $KEEP in
        1|y|yes|true) SAVE_TAG="$IMAGE" ;;
        *:*)          SAVE_TAG="$KEEP" ;;
        *)            SAVE_TAG="${IMAGE_REPO}:${KEEP}" ;;
    esac

    # Capture the container id so it can be committed after the run. `mktemp`
    # would create the file itself and docker refuses a cidfile path that
    # already exists, so point it at a `cid` inside a fresh directory instead.
    CID_DIR="$(mktemp -d)"
    CID_FILE="${CID_DIR}/cid"
    ARGS+=(--cidfile "$CID_FILE")

    # The container is dealt with after the run; this only tidies the cidfile.
    trap 'rm -rf "$CID_DIR"' EXIT
else
    ARGS+=(--rm)
fi

# `id -g` reports the *current* primary group, which is the docker group when
# invoked under `newgrp docker` / `sg docker`. Look the group up by user name
# instead so the container user always matches your login group.
HOST_UID=$(id -u)
HOST_GID=$(id -g "$(id -un)")

if [[ -n ${REBUILD:-} ]] || ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    docker build \
        --build-arg "UID=$HOST_UID" \
        --build-arg "GID=$HOST_GID" \
        -t "$IMAGE" \
        "$DEVCONTAINER_DIR"
fi

case ${2:-} in
    auto) CMD=(claude --dangerously-skip-permissions) ;;
    "")   CMD=(/bin/bash) ;;
    *)    CMD=("${@:2}") ;;
esac

# Allocate a TTY only when we have one, so that non-interactive invocations
# (scripts, CI, `run.sh ctest ...` from a pipe) do not fail.
ARGS+=(-i)
[[ -t 0 && -t 1 ]] && ARGS+=(-t)

# Hand gh a token only if one is set; otherwise leave GH_TOKEN out entirely.
[[ -n ${GH_TOKEN_CLAUDE:-} ]] && ARGS+=(--env GH_TOKEN="$GH_TOKEN_CLAUDE")

# TSan calls`personality(ADDR_NO_RANDOMIZE)`, which blocked by the default seccomp profile. Use `--cap-add=SYS_PTRACE`
# and `--security-opt seccomp=unconfined` to fix this.
#
# `set -e` would abort the script before the commit below, so take the status
# by hand rather than letting the failure propagate here.
STATUS=0
docker run "${ARGS[@]}" \
    --hostname libsg-dev \
    --volume "$DIR:/workspace" \
    --workdir /workspace \
    --volume libsg-claude-config:/home/dev/.claude \
    --cap-add=SYS_PTRACE \
    --security-opt seccomp=unconfined \
    "$IMAGE" \
    "${CMD[@]}" || STATUS=$?

# Only a clean exit is worth saving. On anything else the container is left in
# place rather than removed, so you can still inspect or commit it by hand.
#
# `docker commit` also copies the container's config into the image, which
# would bake in the GH_TOKEN value and make whatever command was run here the
# image's default CMD. Reset both.
if [[ -n ${SAVE_TAG:-} && -s ${CID_FILE:-} ]]; then
    CID="$(<"$CID_FILE")"
    if [[ $STATUS -ne 0 ]]; then
        echo "Exited with status ${STATUS}; not committing." >&2
        echo "Container ${CID:0:12} kept (\`docker rm ${CID:0:12}\` to discard)." >&2
    elif docker commit \
            --change 'ENV GH_TOKEN=' \
            --change 'CMD ["/bin/bash"]' \
            "$CID" "$SAVE_TAG" >/dev/null; then
        docker rm "$CID" >/dev/null
        echo "Saved ${SAVE_TAG}." >&2
    else
        echo "Commit failed; container ${CID:0:12} kept." >&2
        STATUS=1
    fi
fi

exit "$STATUS"

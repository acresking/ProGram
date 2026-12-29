#!/bin/bash
# Downloads the newest saved build with the name $1 made by this repository's main branch into
# the folder $2. Prints nothing useful and leaves the folder empty when there is none.
set -eo pipefail
name=$1 dir=$2
mkdir -p "$dir"
run=$(gh api "repos/$GITHUB_REPOSITORY/actions/artifacts?name=$name&per_page=50" --jq "
  [.artifacts[] | select(.expired == false and .workflow_run.head_branch == \"main\"
    and .workflow_run.head_repository_id == .workflow_run.repository_id)]
  | sort_by(.created_at) | last | .workflow_run.id // empty")
if [ -z "$run" ]; then echo "No saved build yet: everything will be compiled."; exit 0; fi
echo "Continuing from the build of run $run."
gh run download "$run" -R "$GITHUB_REPOSITORY" -n "$name" -D "$dir"
ls -l "$dir"

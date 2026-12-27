#!/bin/sh -

set -e
exec 2>/dev/null

git log -n 1 --date=iso --abbrev=16 --pretty="format:\
PROJECT=${PROJECT}%n\
COMMIT_VERSION=%(describe:abbrev=6)%n\
COMMIT_ID=%H%n\
COMMIT_MAGIC=%h%n\
COMMIT_NAME=%cn <%ce>%n\
COMMIT_DATE=%ci%n\
COMMIT_TIME=%ct%n\
AUTHOR_NAME=%an <%ae>%n\
AUTHOR_DATE=%ai%n\
AUTHOR_TIME=%at%n\
"

printf 'BRANCH=%s' "$(git branch --show-current)"

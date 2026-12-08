#!/bin/sh
# Stands in for xdg-open on a desktop with nothing to open the file with
echo "xdg-open: no method available for opening '$1'" >&2
exit 3

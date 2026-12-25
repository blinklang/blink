#!/bin/sh
# Run one command in a network of its own, with loopback up and nothing else.
#
#   scripts/private_net.sh <command...>
#
# A test that binds a fixed port then fails only for its own reasons, not since
# another program on the machine holds the port.
#
# The command keeps the caller's uid and gid and gets no capability, so a test of
# a refused read still sees the refusal. Setting loopback up needs CAP_NET_ADMIN in
# the namespace, so that one step has it and setpriv drops it before the command.
# Every step is an exec: the command keeps this pid, so a time limit or a signal
# reaches it.
#
# What differs for the command: it reaches no other host, a supplementary group
# reads as `nobody`, a file of another user reads as uid 65534, and a setuid
# program gives no other user.
#
# Exit: the command's own code. Not 0 when the machine refuses the namespace; the
# command did not run then.
set -u
exec unshare --user --map-current-user --keep-caps --net \
    sh -c 'ip link set lo up && exec setpriv --ambient-caps=-all --inh-caps=-all "$@"' sh "$@"

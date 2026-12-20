#!/bin/bash
# TEST-ONLY keys and certificates for the local TLS test server. The private keys here are
# public on purpose: never trust ca.pem anywhere outside the tests.
#
# Regenerates every file in this directory with the openssl binary. The tests never run it.
#   tests/tls_fixture/certs/gen_certs.sh
set -eu
cd "$(dirname "$0")"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

days=36500
subj="/O=Blink Test"

# new_key <name>: an EC P-256 key in PKCS#8 PEM.
new_key() {
    openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out "$1.key" 2> /dev/null
}

# leaf <name> <CN> <SAN list> <start|-> <end|-> <signer: ca|self>
leaf() {
    name="$1"; cn="$2"; san="$3"; start="$4"; end="$5"; signer="$6"
    new_key "$name"
    cat > "$work/$name.ext" <<EXT
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = ${eku:-serverAuth}
subjectAltName = $san
subjectKeyIdentifier = hash
EXT
    openssl req -new -key "$name.key" -subj "$subj/CN=$cn" -out "$work/$name.csr"
    if [ "$start" = "-" ]; then
        # Dates relative to now: 100 years.
        when="-days $days"
    else
        when="-not_before $start -not_after $end"
    fi
    if [ "$signer" = "ca" ]; then
        # shellcheck disable=SC2086
        openssl x509 -req -in "$work/$name.csr" -CA ca.pem -CAkey ca.key -set_serial "0x$(openssl rand -hex 8)" \
            $when -sha256 -extfile "$work/$name.ext" -out "$name.pem" 2> /dev/null
    else
        # shellcheck disable=SC2086
        openssl x509 -req -in "$work/$name.csr" -signkey "$name.key" -set_serial "0x$(openssl rand -hex 8)" \
            $when -sha256 -extfile "$work/$name.ext" -out "$name.pem" 2> /dev/null
    fi
}

new_key ca
cat > "$work/ca.ext" <<EXT
basicConstraints = critical,CA:TRUE
keyUsage = critical,keyCertSign,cRLSign
subjectKeyIdentifier = hash
EXT
openssl req -new -key ca.key -subj "$subj/CN=Blink Test CA" -out "$work/ca.csr"
openssl x509 -req -in "$work/ca.csr" -signkey ca.key -set_serial "0x$(openssl rand -hex 8)" \
    -days "$days" -sha256 -extfile "$work/ca.ext" -out ca.pem 2> /dev/null

leaf good "good.test" "DNS:good.test,DNS:www.good.test" - - ca
leaf ip "ip.test" "IP:127.0.0.1" - - ca
leaf ip6 "ip6.test" "IP:::1,IP:127.0.0.1" - - ca
leaf wrong_name "other.test" "DNS:other.test,DNS:www.other.test" - - ca
leaf expired "good.test" "DNS:good.test" 20190101000000Z 20200101000000Z ca
leaf selfsigned "good.test" "DNS:good.test" - - self
eku=clientAuth leaf client "client.test" "DNS:client.test" - - ca

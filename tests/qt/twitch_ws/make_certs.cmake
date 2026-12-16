# SPDX-License-Identifier: GPL-3.0-or-later
# TWITCH-WS (#1347) CTest setup fixture: generates the loopback peer's test certificates under the
# build tree with the openssl CLI, so no key or certificate is ever in source (1347.1). Run as
#   cmake -DOPENSSL=<openssl> -DOUT=<dir> -P make_certs.cmake
# Output: ca.pem (the trusted test CA), and for each identity a <name>.pem/<name>.key pair:
#   peer    IP 127.0.0.1, signed by the test CA
#   wrong   DNS example.invalid, signed by the test CA (row F3)
#   rogue   IP 127.0.0.1, signed by a second CA the port does not trust (row F2)
if(NOT OPENSSL OR NOT OUT)
    message(FATAL_ERROR "make_certs.cmake needs -DOPENSSL=<openssl> and -DOUT=<dir>")
endif()
file(MAKE_DIRECTORY "${OUT}")
file(WRITE "${OUT}/openssl.cnf" "[req]
distinguished_name = dn
prompt = no
[dn]
CN = unused
[ca]
basicConstraints = critical,CA:TRUE
keyUsage = critical,keyCertSign,cRLSign
subjectKeyIdentifier = hash
[peer]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth
subjectAltName = IP:127.0.0.1
[wrong]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth
subjectAltName = DNS:example.invalid
[rogue]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth
subjectAltName = IP:127.0.0.1
")

function(run_openssl)
    execute_process(COMMAND "${OPENSSL}" ${ARGN} WORKING_DIRECTORY "${OUT}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "openssl ${ARGN} failed (${result}): ${output}")
    endif()
endfunction()

# A P-256 key in <name>.key (unencrypted PEM).
function(make_key name)
    run_openssl(genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out "${name}.key")
endfunction()

# A self-signed CA certificate <name>.pem.
function(make_ca name subject)
    make_key(${name})
    run_openssl(req -new -x509 -config openssl.cnf -extensions ca -key "${name}.key"
        -subj "/CN=${subject}" -days 30 -out "${name}.pem")
endfunction()

# A server certificate <name>.pem with the [<name>] extensions, signed by CA <ca>.
function(make_leaf name subject ca serial)
    make_key(${name})
    run_openssl(req -new -config openssl.cnf -key "${name}.key" -subj "/CN=${subject}"
        -out "${name}.csr")
    run_openssl(x509 -req -in "${name}.csr" -CA "${ca}.pem" -CAkey "${ca}.key" -set_serial ${serial}
        -days 30 -extfile openssl.cnf -extensions ${name} -out "${name}.pem")
endfunction()

make_ca(ca "twitch-ws test CA")
make_ca(rogue-ca "twitch-ws untrusted CA")
make_leaf(peer 127.0.0.1 ca 2)
make_leaf(wrong example.invalid ca 3)
make_leaf(rogue 127.0.0.1 rogue-ca 4)

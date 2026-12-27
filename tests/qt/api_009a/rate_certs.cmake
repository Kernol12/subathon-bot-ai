# SPDX-License-Identifier: GPL-3.0-or-later
# #1815 CTest setup fixture: the test certificates of ../twitch_001c/make_certs.cmake in a folder of
# their own, and one more pair: rates, api.frankfurter.dev, signed by the test CA.
include("${CMAKE_CURRENT_LIST_DIR}/../twitch_001c/make_certs.cmake")
file(APPEND "${OUT}/openssl.cnf" "[rates]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth
subjectAltName = DNS:api.frankfurter.dev
")
make_leaf(rates api.frankfurter.dev ca 6)

#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test the single sign-on with a real Kerberos server (MIT Kerberos). The
# server has its own directory and port, thus the system does not change.
#
# Usage: kerberos.sh TEST_PROGRAM [ARGUMENTS]
# SERVICE is the service of the server: "vnc" is the default, and RDP has "TERMSRV".
# It needs the packages krb5-kdc, krb5-admin-server and krb5-user.
set -euo pipefail

service=${SERVICE:-vnc}/localhost
PATH=$PATH:/usr/sbin:/sbin
directory=$(mktemp -d)
trap 'kill $server 2>/dev/null || true; rm -rf "$directory"' EXIT
server=

export KRB5_CONFIG=$directory/krb5.conf
export KRB5_KDC_PROFILE=$directory/kdc.conf
export KRB5_KTNAME=FILE:$directory/server.keytab
export KRB5CCNAME=FILE:$directory/tickets

cat >"$KRB5_CONFIG" <<END
[libdefaults]
  default_realm = SOLIDVNC.TEST
  dns_lookup_kdc = false
  dns_lookup_realm = false
  dns_canonicalize_hostname = false
  qualify_shortname = ""
[realms]
  SOLIDVNC.TEST = {
    kdc = 127.0.0.1:18888
  }
[domain_realm]
  localhost = SOLIDVNC.TEST
END
cat >"$KRB5_KDC_PROFILE" <<END
[kdcdefaults]
  kdc_listen = 127.0.0.1:18888
  kdc_tcp_listen = 127.0.0.1:18888
[realms]
  SOLIDVNC.TEST = {
    database_name = $directory/principal
    key_stash_file = $directory/stash
  }
[logging]
  kdc = FILE:$directory/kdc.log
END

kdb5_util create -s -P master -r SOLIDVNC.TEST >/dev/null
kadmin.local -q "addprinc -pw secret sam" >/dev/null
kadmin.local -q "addprinc -randkey $service" >/dev/null
kadmin.local -q "ktadd -k $directory/server.keytab $service" >/dev/null
krb5kdc -n &
server=$!
for _ in $(seq 50); do
  if kinit sam <<<secret >/dev/null 2>&1; then break; fi
  sleep 0.1
done
klist

SOLIDVNC_KERBEROS_USER=sam@SOLIDVNC.TEST "$@"

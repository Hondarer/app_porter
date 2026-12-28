#!/usr/bin/env python3
"""OpenSSL コマンドで相互認証テスト専用の証明書と秘密鍵を生成します。"""

import os
from pathlib import Path
import shutil
import ssl
import subprocess
import tempfile

# 証明書の一覧の上限 [byte]。potr_auth.h の POTR_INTERNAL_AUTH_CERTIFICATE_LIST_MAX と合わせる。
CERTIFICATE_LIST_MAX = 16384


def run_openssl(directory, *arguments):
    """失敗時に生成を中断します。"""
    try:
        subprocess.run(
            ["openssl", *arguments], cwd=directory, check=True,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
    except subprocess.CalledProcessError as error:
        raise RuntimeError(error.stderr.decode("utf-8")) from error


def generate(destination):
    """すべてのテスト用 PEM を生成します。"""
    generate_identities(destination)
    generate_list_limit(destination)


def generate_identities(destination):
    """固定した有効期間と識別名を持つテスト用 PEM を生成します。鍵は毎回生成します。"""
    with tempfile.TemporaryDirectory(prefix="porter-auth-certificates-") as temporary:
        directory = Path(temporary)
        (directory / "issued").mkdir()
        (directory / "index.txt").write_text("", encoding="utf-8")
        (directory / "serial").write_text("1000\n", encoding="utf-8")
        (directory / "crlnumber").write_text("1000\n", encoding="utf-8")
        (directory / "ca.conf").write_text(
            """[ca]
default_ca = issuer
[issuer]
database = index.txt
serial = serial
crlnumber = crlnumber
new_certs_dir = issued
certificate = ca.pem
private_key = ca-key.pem
default_md = sha256
default_days = 36500
default_crl_days = 36500
unique_subject = no
policy = names
[names]
commonName = supplied
[authority]
basicConstraints = critical,CA:true
keyUsage = critical,keyCertSign,cRLSign
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid:always
[dns]
basicConstraints = critical,CA:false
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth,clientAuth
subjectAltName = DNS:porter.test
[uri]
basicConstraints = critical,CA:false
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth,clientAuth
subjectAltName = URI:urn:porter:peer
[wildcard]
basicConstraints = critical,CA:false
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth,clientAuth
subjectAltName = DNS:*.porter.test
[common_name]
basicConstraints = critical,CA:false
keyUsage = critical,digitalSignature
extendedKeyUsage = serverAuth,clientAuth
""", encoding="utf-8",
        )

        def request(name, subject=None, reuse_key=None):
            key = f"{name}-key.pem"
            if reuse_key is None:
                run_openssl(directory, "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", key)
            else:
                shutil.copyfile(directory / f"{reuse_key}-key.pem", directory / key)
            run_openssl(directory, "req", "-new", "-key", key, "-subj", f"/CN={subject or name}", "-out", f"{name}.csr")

        request("ca")
        run_openssl(directory, "ca", "-batch", "-selfsign", "-config", "ca.conf", "-keyfile", "ca-key.pem",
                    "-in", "ca.csr", "-out", "ca.pem", "-notext", "-extensions", "authority",
                    "-startdate", "20200101000000Z", "-enddate", "21200101000000Z")
        request("other_ca")
        run_openssl(directory, "ca", "-batch", "-selfsign", "-config", "ca.conf", "-keyfile", "other_ca-key.pem",
                    "-in", "other_ca.csr", "-out", "other_ca.pem", "-notext", "-extensions", "authority",
                    "-startdate", "20200101000000Z", "-enddate", "21200101000000Z")
        identities = [
            ("client", "dns", None), ("server", "uri", None), ("foreign", "dns", None),
            ("expired", "dns", None), ("revoked", "dns", None), ("unregistered", "dns", None),
            ("same_key", "dns", "client"), ("wildcard", "wildcard", None),
            ("common_name", "common_name", None),
        ]
        for name, extension, reuse_key in identities:
            request(name, "porter.test", reuse_key)
            start, end = "20200101000000Z", "21200101000000Z"
            if name == "expired":
                start, end = "20000101000000Z", "20010101000000Z"
            issuer = "ca"
            if name == "foreign":
                issuer = "other_ca"
            run_openssl(directory, "ca", "-batch", "-config", "ca.conf", "-cert", f"{issuer}.pem",
                        "-keyfile", f"{issuer}-key.pem", "-in", f"{name}.csr", "-out", f"{name}.pem", "-notext",
                        "-extensions", extension, "-startdate", start, "-enddate", end)
        run_openssl(directory, "ca", "-batch", "-config", "ca.conf", "-revoke", "revoked.pem")
        run_openssl(directory, "ca", "-batch", "-config", "ca.conf", "-gencrl", "-out", "crl.pem",
                    "-crldays", "36500")
        # openssl ca は過去の nextUpdate を指定できないため、生成の 1 秒後に過ぎる日時を指定する。
        run_openssl(directory, "ca", "-batch", "-config", "ca.conf", "-gencrl", "-out", "expired_crl.pem",
                    "-crlsec", "1")
        run_openssl(directory, "ca", "-batch", "-config", "ca.conf", "-revoke", "client.pem")
        run_openssl(directory, "ca", "-batch", "-config", "ca.conf", "-gencrl", "-out", "client_revoked_crl.pem",
                    "-crldays", "36500")
        outputs = ["ca.pem", "other_ca.pem", "crl.pem", "expired_crl.pem", "client_revoked_crl.pem"]
        for name, _, _ in identities:
            outputs += [f"{name}.pem", f"{name}-key.pem"]
        for name in outputs:
            shutil.copyfile(directory / name, destination / name)
            os.chmod(destination / name, 0o644)


def generate_list_limit(destination):
    """証明書の一覧の上限の前後になる大きさの証明書を生成します。

    ECDSA の署名は大きさが発行ごとに変わるため、署名の大きさが一定の RSA を使います。
    """
    with tempfile.TemporaryDirectory(prefix="porter-auth-list-limit-") as temporary:
        directory = Path(temporary)

        def der_size(name):
            return len(ssl.PEM_cert_to_DER_cert((directory / f"{name}.pem").read_text(encoding="ascii")))

        def issue(name, serial, extensions, issuer):
            (directory / "issue.conf").write_text(extensions, encoding="utf-8")
            (directory / "index.txt").write_text("", encoding="utf-8")
            (directory / "serial").write_text(f"{serial}\n", encoding="utf-8")
            arguments = ["-cert", f"{issuer}.pem", "-in", "limit.csr"]
            if issuer == name:
                arguments = ["-selfsign", "-in", f"{name}.csr"]
            run_openssl(directory, "ca", "-batch", "-config", "issue.conf", "-keyfile", f"{issuer}-key.pem",
                        *arguments, "-out", f"{name}.pem", "-notext", "-extensions", "issued",
                        "-startdate", "20200101000000Z", "-enddate", "21200101000000Z")

        def extensions(lines):
            return """[ca]
default_ca = issuer
[issuer]
database = index.txt
serial = serial
new_certs_dir = .
default_md = sha256
unique_subject = no
policy = names
[names]
commonName = supplied
[issued]
""" + "\n".join(lines) + "\n"

        def issue_sized(name, serial, size):
            """大きさが size バイトになるように、独自の拡張の長さを調整して発行します。"""
            padding = size - 1000
            for _ in range(3):
                issue(name, serial, extensions([
                    "basicConstraints = critical,CA:false",
                    "keyUsage = critical,digitalSignature",
                    "extendedKeyUsage = serverAuth,clientAuth",
                    "subjectAltName = DNS:porter.test",
                    f"1.3.6.1.4.1.32473.1 = ASN1:UTF8String:{'x' * padding}",
                ]), "limit_ca")
                difference = size - der_size(name)
                if difference == 0:
                    return
                padding += difference
            raise RuntimeError(f"{name}: could not adjust the certificate to {size} bytes")

        for name in ("limit_ca", "limit"):
            run_openssl(directory, "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048",
                        "-out", f"{name}-key.pem")
            run_openssl(directory, "req", "-new", "-key", f"{name}-key.pem", "-subj", f"/CN={name}",
                        "-out", f"{name}.csr")
        issue("limit_ca", "2000", extensions([
            "basicConstraints = critical,CA:true",
            "keyUsage = critical,keyCertSign,cRLSign",
            "subjectKeyIdentifier = hash",
        ]), "limit_ca")

        # 一覧の全体と証明書 1 つに付く長さの欄は、TLS 1.3 では 4 バイトと 5 バイト、DTLS 1.2 では 3 バイトずつ。
        single_tls = CERTIFICATE_LIST_MAX - 4 - 5
        single_dtls = CERTIFICATE_LIST_MAX - 3 - 3
        chain_tls = CERTIFICATE_LIST_MAX - 4 - 5 * 2 - der_size("limit_ca")
        sizes = [
            ("limit_tls", single_tls), ("limit_tls_over", single_tls + 1),
            ("limit_dtls", single_dtls), ("limit_dtls_over", single_dtls + 1),
            ("limit_chain", chain_tls), ("limit_chain_over", chain_tls + 1),
        ]
        for number, (name, size) in enumerate(sizes):
            issue_sized(name, str(2001 + number), size)
        for name in ["limit_ca.pem", "limit-key.pem"] + [f"{name}.pem" for name, _ in sizes]:
            shutil.copyfile(directory / name, destination / name)
            os.chmod(destination / name, 0o644)


if __name__ == "__main__":
    generate(Path(__file__).resolve().parent)

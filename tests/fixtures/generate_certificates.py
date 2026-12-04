"""Regenerate the deterministic TLS fixtures used by tests/test_ansl.py.

The generated PEM files are committed so CI does not need the ``cryptography``
package or an OpenSSL command-line tool.  Run this script only when the
fixtures must change:

    python tests/fixtures/generate_certificates.py

All private keys here are test material.  The "valid" certificate expires in
2039 but is intentionally backdated, so the suite keeps working without
depending on the wall clock until then.
"""

from datetime import datetime, timedelta, timezone
from pathlib import Path
import ipaddress

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

OUT = Path(__file__).resolve().parent


def key():
    return rsa.generate_private_key(public_exponent=65537, key_size=2048)


def name(common_name):
    return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, common_name)])


def write(stem, certificate, private_key):
    (OUT / f"{stem}.pem").write_bytes(certificate.public_bytes(serialization.Encoding.PEM))
    (OUT / f"{stem}-key.pem").write_bytes(
        private_key.private_bytes(
            serialization.Encoding.PEM,
            serialization.PrivateFormat.TraditionalOpenSSL,
            serialization.NoEncryption(),
        )
    )


def issue(*, subject, issuer, issuer_key, not_before, not_after, san, ca=False,
          self_signed=False):
    private_key = key()
    public_key = private_key.public_key()
    builder = (
        x509.CertificateBuilder()
        .subject_name(subject)
        .issuer_name(subject if self_signed else issuer)
        .public_key(public_key)
        .serial_number(x509.random_serial_number())
        .not_valid_before(not_before)
        .not_valid_after(not_after)
        .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True)
        .add_extension(
            x509.KeyUsage(
                digital_signature=True,
                content_commitment=False,
                key_encipherment=not ca,
                data_encipherment=False,
                key_agreement=False,
                key_cert_sign=ca,
                crl_sign=ca,
                encipher_only=False,
                decipher_only=False,
            ),
            critical=True,
        )
    )
    if not ca:
        builder = builder.add_extension(
            x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]), critical=False
        )
    if san:
        builder = builder.add_extension(
            x509.SubjectAlternativeName(san), critical=False
        )
    certificate = builder.sign(issuer_key if not self_signed else private_key, hashes.SHA256())
    return certificate, private_key


def main():
    epoch = datetime(2020, 1, 1, tzinfo=timezone.utc)
    valid_until = datetime(2039, 1, 1, tzinfo=timezone.utc)
    expired_since = datetime(2020, 1, 1, tzinfo=timezone.utc)
    expired_from = expired_since - timedelta(days=365)

    ca_key = key()
    ca_certificate = (
        x509.CertificateBuilder()
        .subject_name(name("ANSL Test CA"))
        .issuer_name(name("ANSL Test CA"))
        .public_key(ca_key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(epoch)
        .not_valid_after(valid_until)
        .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
        .add_extension(
            x509.KeyUsage(
                digital_signature=True,
                content_commitment=False,
                key_encipherment=False,
                data_encipherment=False,
                key_agreement=False,
                key_cert_sign=True,
                crl_sign=True,
                encipher_only=False,
                decipher_only=False,
            ),
            critical=True,
        )
        .sign(ca_key, hashes.SHA256())
    )
    write("ca", ca_certificate, ca_key)

    local = [x509.DNSName("localhost"),
             x509.IPAddress(ipaddress.ip_address("127.0.0.1"))]
    for stem, before, after, san in (
        ("valid", epoch, valid_until, local),
        ("expired", expired_from, expired_since, local),
        ("wronghost", epoch, valid_until, [x509.DNSName("wrong.example")]),
    ):
        certificate, private_key = issue(
            subject=name("localhost" if stem != "wronghost" else "wrong.example"),
            issuer=ca_certificate.subject,
            issuer_key=ca_key,
            not_before=before,
            not_after=after,
            san=san,
        )
        write(stem, certificate, private_key)

    self_signed, private_key = issue(
        subject=name("localhost"),
        issuer=name("localhost"),
        issuer_key=ca_key,
        not_before=epoch,
        not_after=valid_until,
        san=local,
        self_signed=True,
    )
    write("selfsigned", self_signed, private_key)


if __name__ == "__main__":
    main()

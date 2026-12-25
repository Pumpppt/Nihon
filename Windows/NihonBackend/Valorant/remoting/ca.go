package remoting

import (
	"crypto/rand"
	"crypto/rsa"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/pem"
	"math/big"
	"nihon/backend/Valorant/state"
	"os"
	"path/filepath"
	"time"
)

func loadOrCreateLocalCA() (*x509.Certificate, *rsa.PrivateKey, []byte, string, error) {
	caDir := state.DataDir()
	_ = os.MkdirAll(caDir, 0o755)
	certPath := filepath.Join(caDir, "nihon-local-ca.crt")
	keyPath := filepath.Join(caDir, "nihon-local-ca.key")

	if certPEM, err := os.ReadFile(certPath); err == nil {
		if keyPEM, err := os.ReadFile(keyPath); err == nil {
			cb, _ := pem.Decode(certPEM)
			kb, _ := pem.Decode(keyPEM)
			if cb != nil && kb != nil {
				caCert, err1 := x509.ParseCertificate(cb.Bytes)
				caKey, err2 := x509.ParsePKCS1PrivateKey(kb.Bytes)
				if err1 == nil && err2 == nil && time.Now().Before(caCert.NotAfter) {
					return caCert, caKey, cb.Bytes, certPath, nil
				}
			}
		}
	}

	caKey, err := rsa.GenerateKey(rand.Reader, 2048)
	if err != nil {
		return nil, nil, nil, "", err
	}
	serial, _ := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	caTmpl := &x509.Certificate{
		SerialNumber:          serial,
		Subject:               pkix.Name{CommonName: "Nihon Local Dev CA", Organization: []string{"Nihon"}},
		NotBefore:             time.Now().Add(-24 * time.Hour),
		NotAfter:              time.Now().Add(10 * 365 * 24 * time.Hour),
		KeyUsage:              x509.KeyUsageCertSign | x509.KeyUsageCRLSign | x509.KeyUsageDigitalSignature,
		BasicConstraintsValid: true,
		IsCA:                  true,
	}
	caDER, err := x509.CreateCertificate(rand.Reader, caTmpl, caTmpl, &caKey.PublicKey, caKey)
	if err != nil {
		return nil, nil, nil, "", err
	}
	caCert, err := x509.ParseCertificate(caDER)
	if err != nil {
		return nil, nil, nil, "", err
	}
	_ = os.WriteFile(certPath, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: caDER}), 0o644)
	_ = os.WriteFile(keyPath, pem.EncodeToMemory(&pem.Block{Type: "RSA PRIVATE KEY", Bytes: x509.MarshalPKCS1PrivateKey(caKey)}), 0o600)
	return caCert, caKey, caDER, certPath, nil
}

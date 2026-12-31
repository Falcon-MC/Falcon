// Command biomeprobe joins an offline server and saves its biome definition list packet.
package main

import (
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"fmt"
	"net"
	"os"
	"time"

	"github.com/df-mc/go-nethernet"
	"github.com/go-jose/go-jose/v4"
	"github.com/go-jose/go-jose/v4/jwt"
	"github.com/sandertv/gophertunnel/minecraft"
	"github.com/sandertv/gophertunnel/minecraft/protocol/login"
	"github.com/sandertv/gophertunnel/minecraft/protocol/packet"
)

type claims struct {
	jwt.Claims
	Key string `json:"cpk"`
}

type offline struct{ minecraft.NetherNetHTTP }

func (o offline) DialContext(ctx context.Context, address string) (net.Conn, error) {
	selected, err := o.NetherNetHTTP.Select(ctx, address)
	if err != nil {
		return nil, err
	}
	key, err := ecdsa.GenerateKey(elliptic.P384(), rand.Reader)
	if err != nil {
		return nil, err
	}
	public := login.MarshalPublicKey(&key.PublicKey)
	options := (&jose.SignerOptions{}).WithHeader("x5u", public)
	signer, err := jose.NewSigner(jose.SigningKey{Algorithm: jose.ES384, Key: key}, options)
	if err != nil {
		return nil, err
	}
	now := time.Now()
	body := claims{jwt.Claims{IssuedAt: jwt.NewNumericDate(now), Expiry: jwt.NewNumericDate(now.Add(time.Hour))}, public}
	token, err := jwt.Signed(signer).Claims(body).Serialize()
	if err != nil {
		return nil, err
	}
	return selected.(minecraft.NetherNetHTTP).DialContextIdentityProvider(ctx, address, token, key, "self")
}

func main() {
	ctx, cancel := context.WithTimeout(context.Background(), 60*time.Second)
	defer cancel()
	saved := false
	dialer := minecraft.Dialer{
		IdentityData: login.IdentityData{DisplayName: "BiomeProbe"},
		ClientData:   login.ClientData{CompatibleWithClientSideChunkGen: true},
		PacketFunc: func(header packet.Header, payload []byte, src, dst net.Addr) {
			if header.PacketID == packet.IDBiomeDefinitionList && !saved {
				saved = true
				fmt.Println("biome definitions:", len(payload), "bytes")
				_ = os.WriteFile(os.Args[2], payload, 0o644)
			}
		},
	}
	network := offline{minecraft.NetherNetHTTP{
		NetherNet: minecraft.NetherNet{Dialer: nethernet.Dialer{AllowIdentitylessServer: true}},
	}}
	conn, err := dialer.DialContextNetwork(ctx, network, os.Args[1])
	if err == nil {
		err = conn.DoSpawnContext(ctx)
		_ = conn.Close()
	}
	fmt.Println("join:", err)
	if !saved {
		os.Exit(1)
	}
}

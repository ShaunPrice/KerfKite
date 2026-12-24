// kerfkite-pendant-tls: KerfKite's TLS relay, the HTTPS of its C++ servers: the phone pendant of the
// workstation server (kerfkite-studio) and the hosted editor (kerfkite-web).
//
// Both servers speak HTTP on the loopback interface. The server starts this program; it listens where clients
// reach it, with TLS 1.2 or later, and passes each connection on to the server. For the pendant its certificate
// is made for each pairing and signed by itself (ECDSA P-256, valid for 30 days), for the machine's name and
// addresses. The pairing link carries the SHA-256 fingerprint of the certificate, and Pocket accepts that
// certificate and no other: no certificate authority can vouch for a machine reached by a private address. The
// private key never leaves this process's memory. With -cert and -key it serves an operator's certificate
// instead; with -proxy-protocol each connection starts with a PROXY protocol (version 1) line naming the client,
// whose address the hosted editor's login limits count.
//
// When it is listening it prints "fingerprint HEX" (empty for an operator's certificate) and "port N", one
// line each. It exits when its standard input closes, so it does not outlive the server that started it.
//
// Two other modes run once and exit: -make-cert writes a self-signed certificate and key for -hosts to -cert
// and -key, never over files that are there; -fetch reads one HTTP request as JSON from standard input (a
// receiver's upload token travels there, never on the command line) and prints its answer as JSON.
//
// Go standard library only (crypto/tls, crypto/x509, crypto/ecdsa, net/http): TLS is not written here.
package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/sha256"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/hex"
	"encoding/json"
	"encoding/pem"
	"errors"
	"flag"
	"fmt"
	"io"
	"math/big"
	"net"
	"net/http"
	"os"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"time"
)

const (
	handshakeTime = 10 * time.Second // as the Python listener's socket timeout
	leaveTime     = 5 * time.Second  // for a client to close its side once it has the whole answer
)

// selfSigned makes a certificate signed by its own key (ECDSA P-256) for the hosts, valid from five minutes
// before now for the days: its DER bytes and private key.
func selfSigned(name string, hosts []string, days int, now time.Time) (tls.Certificate, []byte, error) {
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return tls.Certificate{}, nil, err
	}
	// A positive serial of up to 159 random bits, as RFC 5280 allows and cryptography's random_serial_number gives.
	serial, err := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 159))
	if err != nil {
		return tls.Certificate{}, nil, err
	}
	serial.Add(serial, big.NewInt(1))
	subject := pkix.Name{CommonName: name}
	template := &x509.Certificate{
		SerialNumber:          serial,
		Subject:               subject,
		Issuer:                subject,
		NotBefore:             now.Add(-5 * time.Minute),
		NotAfter:              now.Add(time.Duration(days) * 24 * time.Hour),
		BasicConstraintsValid: true,
		IsCA:                  false,
	}
	seen := map[string]bool{}
	for _, host := range hosts {
		host = strings.TrimSpace(host)
		if host == "" || seen[host] {
			continue
		}
		seen[host] = true
		if ip := net.ParseIP(host); ip != nil {
			template.IPAddresses = append(template.IPAddresses, ip)
		} else {
			template.DNSNames = append(template.DNSNames, host)
		}
	}
	der, err := x509.CreateCertificate(rand.Reader, template, template, &key.PublicKey, key)
	if err != nil {
		return tls.Certificate{}, nil, err
	}
	leaf, err := x509.ParseCertificate(der)
	if err != nil {
		return tls.Certificate{}, nil, err
	}
	return tls.Certificate{Certificate: [][]byte{der}, PrivateKey: key, Leaf: leaf}, der, nil
}

// pairing makes the certificate for one pairing: its DER bytes and private key.
func pairing(hosts []string, days int, now time.Time) (tls.Certificate, []byte, error) {
	names := []string{}
	for _, host := range hosts {
		// A certificate holds ASCII names only, and a computer may be called BÜRO-PC. The phone goes by the fingerprint.
		if !strings.ContainsFunc(host, func(r rune) bool { return r > 126 }) {
			names = append(names, host)
		}
	}
	return selfSigned("KerfKite Studio phone pendant", append(names, "localhost", "127.0.0.1"), days, now)
}

// makeCertificate writes a certificate for the hosts (the first is its common name) and its PKCS #8 key as PEM
// files, as the Python hosted editor's certificate command did, refusing to replace a file that is there.
func makeCertificate(certFile, keyFile string, hosts []string, days int, now time.Time) error {
	if len(hosts) == 0 || strings.TrimSpace(hosts[0]) == "" {
		return errors.New("give -hosts for the certificate")
	}
	certificate, der, err := selfSigned(strings.TrimSpace(hosts[0]), hosts, days, now)
	if err != nil {
		return err
	}
	encoded, err := x509.MarshalPKCS8PrivateKey(certificate.PrivateKey)
	if err != nil {
		return err
	}
	for _, file := range []string{certFile, keyFile} {
		if _, err := os.Lstat(file); err == nil {
			return errors.New("Certificate/key already exists; refusing to overwrite")
		}
	}
	write := func(file string, mode os.FileMode, block *pem.Block) error {
		out, err := os.OpenFile(file, os.O_WRONLY|os.O_CREATE|os.O_EXCL, mode)
		if err != nil {
			return err
		}
		if err := pem.Encode(out, block); err != nil {
			out.Close()
			return err
		}
		return out.Close()
	}
	if err := write(keyFile, 0o600, &pem.Block{Type: "PRIVATE KEY", Bytes: encoded}); err != nil {
		return err
	}
	if err := write(certFile, 0o644, &pem.Block{Type: "CERTIFICATE", Bytes: der}); err != nil {
		os.Remove(keyFile) // no private key is left without its certificate
		return err
	}
	return nil
}

// proxyLine is the PROXY protocol's version 1 line for a connection (haproxy.org's proxy-protocol.txt, 2.1).
func proxyLine(client, local net.Addr) string {
	from, ok := client.(*net.TCPAddr)
	to, ok2 := local.(*net.TCPAddr)
	if !ok || !ok2 {
		return "PROXY UNKNOWN\r\n"
	}
	if from.IP.To4() != nil && to.IP.To4() != nil {
		return fmt.Sprintf("PROXY TCP4 %s %s %d %d\r\n", from.IP.To4(), to.IP.To4(), from.Port, to.Port)
	}
	six := func(ip net.IP) string {
		if v4 := ip.To4(); v4 != nil {
			return "::ffff:" + v4.String() // TCP6 names both ends in IPv6's notation
		}
		return ip.String()
	}
	return fmt.Sprintf("PROXY TCP6 %s %s %d %d\r\n", six(from.IP), six(to.IP), from.Port, to.Port)
}

func fingerprint(der []byte) string {
	sum := sha256.Sum256(der)
	return hex.EncodeToString(sum[:])
}

// limits are how long a connection may last, how many there may be at once, and whether each is announced
// with a PROXY protocol line.
type limits struct {
	connectionTime time.Duration
	maxConnections int
	proxy          bool
}

// How far a connection has come.
const (
	asking = iota
	answering
	answered // all of the answer is on its way: it waits for the client to close
)

// place is a client's connection and how far it has come.
type place struct {
	net.Conn
	stage atomic.Int32
}

func (p *place) Write(b []byte) (int, error) {
	p.stage.Store(answering)
	return p.Conn.Write(b)
}

// relay passes one client's connection to the server's listener on the loopback interface.
func relay(p *place, upstream string, limit limits) {
	phone := p.Conn
	defer phone.Close()
	if conn, ok := phone.(*tls.Conn); ok {
		phone.SetDeadline(time.Now().Add(handshakeTime))
		if conn.Handshake() != nil {
			return // a phone that gives up, or a client without the pinned certificate, is routine
		}
	}
	phone.SetDeadline(time.Now().Add(limit.connectionTime))
	listener, err := net.DialTimeout("tcp", upstream, handshakeTime)
	if err != nil {
		return
	}
	defer listener.Close()
	listener.SetDeadline(time.Now().Add(limit.connectionTime))
	if limit.proxy {
		if _, err := io.WriteString(listener, proxyLine(phone.RemoteAddr(), phone.LocalAddr())); err != nil {
			return
		}
	}
	done := make(chan struct{}, 2)
	go func() {
		io.Copy(listener, phone)
		if tcp, ok := listener.(*net.TCPConn); ok {
			tcp.CloseWrite() // the request is complete: the listener answers and closes
		}
		done <- struct{}{}
	}()
	go func() {
		io.Copy(p, listener)
		p.stage.Store(answered)
		if conn, ok := phone.(*tls.Conn); ok {
			conn.CloseWrite()
		}
		// The server has finished. A client whose link has died never closes: it does not keep its place.
		phone.SetReadDeadline(time.Now().Add(leaveTime))
		done <- struct{}{}
	}()
	<-done
	<-done
}

// serve relays the listener's connections, limit.maxConnections at once. When there are as many, one is closed for the
// next: the first that has its answer and did not close, else the one that has waited the longest without an answer,
// else the oldest. Nobody may keep out a connection that has something to ask, the pendant's Stop above all.
func serve(listener net.Listener, upstream string, limit limits) {
	var mu sync.Mutex
	var places []*place // in order of arrival
	for {
		phone, err := listener.Accept()
		if err != nil {
			if errors.Is(err, net.ErrClosed) {
				return
			}
			time.Sleep(50 * time.Millisecond)
			continue
		}
		mu.Lock()
		if len(places) >= limit.maxConnections {
			gone := 0
			for _, stage := range []int32{answered, asking} {
				if at := slices.IndexFunc(places, func(p *place) bool { return p.stage.Load() == stage }); at >= 0 {
					gone = at
					break
				}
			}
			go places[gone].Close()
			places = slices.Delete(places, gone, gone+1)
		}
		p := &place{Conn: phone}
		places = append(places, p)
		mu.Unlock()
		go func() {
			relay(p, upstream, limit)
			mu.Lock()
			defer mu.Unlock()
			if at := slices.Index(places, p); at >= 0 {
				places = slices.Delete(places, at, at+1)
			}
		}()
	}
}

// request is what -fetch reads: one HTTP request to make.
type request struct {
	Method    string            `json:"method"`
	URL       string            `json:"url"`
	Headers   map[string]string `json:"headers"`
	Body      string            `json:"body"`
	CAFile    string            `json:"ca_file"` // trust only the certificates in this PEM file; the system's when empty
	Timeout   float64           `json:"timeout_seconds"`
	Limit     int64             `json:"limit"`      // the most of the answer's body to read
	CheckOnly bool              `json:"check_only"` // only read ca_file: {} when it holds a certificate
	// For a URL whose host is an address: the name the TLS certificate is checked for (and sent as SNI where it is
	// one), and the Host header to send, so that an address resolved beforehand is the one connected to.
	ServerName string `json:"server_name"`
	Host       string `json:"host"`
}

// answer is what -fetch prints: the status, the headers and the body (base64 in JSON), or what went wrong. Its head
// is also given as lines, as Python's http.client read it (which refused more than 99 header lines, or a line of
// more than 65536 bytes): the header lines of its longest head, and its longest line with the line's end.
type answer struct {
	Status      int                 `json:"status,omitempty"`
	Headers     map[string][]string `json:"headers,omitempty"` // as the receiver sent them, each name in Go's canonical form
	Body        []byte              `json:"body,omitempty"`
	HeadLines   int                 `json:"head_lines,omitempty"`
	LongestLine int                 `json:"longest_line,omitempty"`
	Head        string              `json:"head,omitempty"`  // the last head's header lines, ends kept, each byte a character
	Short       bool                `json:"short,omitempty"` // the body ended before its Content-Length
	Error       string              `json:"error,omitempty"`
}

// recorder keeps the first bytes a connection reads, which hold the answer's head.
type recorder struct {
	net.Conn
	mu   sync.Mutex
	read []byte
}

func (r *recorder) Read(p []byte) (int, error) {
	n, err := r.Conn.Read(p)
	r.mu.Lock()
	if room := 1<<20 - len(r.read); room > 0 && n > 0 {
		r.read = append(r.read, p[:min(n, room)]...)
	}
	r.mu.Unlock()
	return n, err
}

func (r *recorder) recorded() []byte {
	r.mu.Lock()
	defer r.mu.Unlock()
	return r.read
}

// headLines reads the heads at the start of an answer as http.client reads them: a status line, header lines up to an
// empty one (or the end), and after an interim "100 Continue" the head that follows it. It gives the most header
// lines one head had, the longest line, and the last head's header lines through the empty one, read as ISO 8859-1
// as http.client reads them.
func headLines(data []byte) (most, longest int, head string) {
	for len(data) > 0 {
		status := true
		continued := false
		lines := 0
		var fields []rune
		for len(data) > 0 {
			end := bytes.IndexByte(data, '\n') + 1
			if end == 0 {
				end = len(data)
			}
			line := data[:end]
			data = data[end:]
			longest = max(longest, len(line))
			if status {
				words := strings.Fields(string(line))
				continued = len(words) > 1 && words[1] == "100"
				status = false
				continue
			}
			for _, b := range line {
				fields = append(fields, rune(b))
			}
			if len(bytes.TrimRight(line, "\r\n")) == 0 {
				break
			}
			lines++
		}
		most = max(most, lines)
		head = string(fields)
		if !continued {
			break
		}
	}
	return most, longest, head
}

// fetch makes the request as urllib did for the hosted editor's receivers: no proxy, no redirects followed, TLS
// 1.2 or later with the receiver's own certificate authority if it has one, and a bounded answer.
func fetch(in io.Reader) answer {
	var r request
	if err := json.NewDecoder(io.LimitReader(in, 64<<20)).Decode(&r); err != nil {
		return answer{Error: "the request is not JSON"}
	}
	config := &tls.Config{MinVersion: tls.VersionTLS12}
	if r.CAFile != "" {
		text, err := os.ReadFile(r.CAFile)
		pool := x509.NewCertPool()
		if err != nil || !pool.AppendCertsFromPEM(text) {
			return answer{Error: "ca_file"}
		}
		config.RootCAs = pool
	}
	if r.CheckOnly {
		return answer{}
	}
	timeout := time.Duration(r.Timeout * float64(time.Second))
	if timeout <= 0 {
		timeout = 15 * time.Second
	}
	// The one connection the request is made on, recorded for the answer's head.
	var opened struct {
		sync.Mutex
		conn *recorder
	}
	keep := func(conn net.Conn, err error) (net.Conn, error) {
		if err != nil {
			return nil, err
		}
		opened.Lock()
		defer opened.Unlock()
		opened.conn = &recorder{Conn: conn}
		return opened.conn, nil
	}
	dialer := &net.Dialer{}
	client := &http.Client{
		// A Transport whose Proxy is nil uses no proxy (only DefaultTransport reads HTTPS_PROXY and the like): the
		// token and the file go to the receiver and nowhere else.
		Transport: &http.Transport{
			Proxy: nil, DisableCompression: true, DisableKeepAlives: true,
			DialContext: func(ctx context.Context, network, address string) (net.Conn, error) {
				return keep(dialer.DialContext(ctx, network, address))
			},
			DialTLSContext: func(ctx context.Context, network, address string) (net.Conn, error) {
				host, _, err := net.SplitHostPort(address)
				if err != nil {
					return nil, err
				}
				verified := config.Clone()
				verified.ServerName = host
				if r.ServerName != "" {
					verified.ServerName = r.ServerName
				}
				return keep((&tls.Dialer{NetDialer: dialer, Config: verified}).DialContext(ctx, network, address))
			},
		},
		Timeout: timeout,
		CheckRedirect: func(*http.Request, []*http.Request) error {
			return http.ErrUseLastResponse // a redirect is an answer that cannot be verified, never followed
		},
	}
	outgoing, err := http.NewRequest(r.Method, r.URL, strings.NewReader(r.Body))
	if err != nil {
		return answer{Error: "the URL cannot be used"}
	}
	for name, value := range r.Headers {
		outgoing.Header.Set(name, value)
	}
	outgoing.Header.Set("User-Agent", "KerfKite-Studio")
	if r.Host != "" {
		outgoing.Host = r.Host
	}
	response, err := client.Do(outgoing)
	if err != nil {
		return answer{Error: "the receiver did not answer"}
	}
	defer response.Body.Close()
	limit := r.Limit
	if limit <= 0 {
		limit = 65537
	}
	body, err := io.ReadAll(io.LimitReader(response.Body, limit))
	// An answer cut short of its Content-Length is what arrived, as http.client's read(amount) gives it; one cut
	// short in its chunks, or by a timeout, did not arrive.
	if err != nil && !(errors.Is(err, io.ErrUnexpectedEOF) && response.ContentLength >= 0) {
		return answer{Error: "the answer did not arrive whole"}
	}
	out := answer{Status: response.StatusCode, Headers: response.Header, Body: body, Short: err != nil}
	opened.Lock()
	if opened.conn != nil {
		out.HeadLines, out.LongestLine, out.Head = headLines(opened.conn.recorded())
	}
	opened.Unlock()
	return out
}

func run(args []string, stdin io.Reader, stdout io.Writer) error {
	flags := flag.NewFlagSet("kerfkite-pendant-tls", flag.ContinueOnError)
	listen := flags.String("listen", "0.0.0.0:8766", "address for the clients: host:port, port 0 for any free port")
	upstream := flags.String("upstream", "", "the server's listener on the loopback interface, 127.0.0.1:port")
	hosts := flags.String("hosts", "", "comma-separated names and addresses the certificate is for")
	days := flags.Int("days", 30, "days the certificate made for this pairing (or by -make-cert) is valid")
	certFile := flags.String("cert", "", "an operator's PEM certificate, in place of one made for the pairing")
	keyFile := flags.String("key", "", "its PEM private key")
	proxy := flags.Bool("proxy-protocol", false, "start each connection to the server with a PROXY protocol line naming the client")
	connections := flags.Int("max-connections", 16, "connections relayed at once; more are closed")
	connectionTime := flags.Duration("connection-time", 2*time.Minute, "how long one connection may last: a request and its answer")
	makeCert := flags.Bool("make-cert", false, "write a self-signed certificate for -hosts to -cert and -key, then exit")
	fetchOnce := flags.Bool("fetch", false, "make the HTTP request read as JSON from standard input, print its answer, then exit")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if *days < 1 || *days > 397 {
		return errors.New("-days must be from 1 to 397")
	}
	if *fetchOnce {
		text, _ := json.Marshal(fetch(stdin))
		fmt.Fprintf(stdout, "%s\n", text)
		return nil
	}
	if *makeCert {
		if *certFile == "" || *keyFile == "" {
			return errors.New("give -cert and -key for the certificate to make")
		}
		if err := makeCertificate(*certFile, *keyFile, strings.Split(*hosts, ","), *days, time.Now()); err != nil {
			return err
		}
		fmt.Fprintln(stdout, "certificate made")
		return nil
	}
	if *connections < 1 || *connections > 1024 {
		return errors.New("-max-connections must be from 1 to 1024")
	}
	if *connectionTime < time.Second || *connectionTime > time.Hour {
		return errors.New("-connection-time must be from 1s to 1h")
	}
	host, _, err := net.SplitHostPort(*upstream)
	if err != nil || (host != "127.0.0.1" && host != "::1" && host != "localhost") {
		return errors.New("give -upstream as the loopback address of the pendant listener")
	}
	if (*certFile == "") != (*keyFile == "") {
		return errors.New("give both -cert and -key, or neither")
	}
	var certificate tls.Certificate
	pin := ""
	if *certFile != "" {
		certificate, err = tls.LoadX509KeyPair(*certFile, *keyFile)
		if err != nil {
			return fmt.Errorf("the monitor certificate could not be read: %w", err)
		}
	} else {
		var der []byte
		certificate, der, err = pairing(strings.Split(*hosts, ","), *days, time.Now())
		if err != nil {
			return fmt.Errorf("the pairing certificate could not be made: %w", err)
		}
		pin = fingerprint(der)
	}
	config := &tls.Config{Certificates: []tls.Certificate{certificate}, MinVersion: tls.VersionTLS12}
	listener, err := tls.Listen("tcp", *listen, config)
	if err != nil {
		return fmt.Errorf("the phone listener could not start: %w", err)
	}
	defer listener.Close()
	fmt.Fprintf(stdout, "fingerprint %s\nport %d\n", pin, listener.Addr().(*net.TCPAddr).Port)
	if f, ok := stdout.(interface{ Sync() error }); ok {
		f.Sync()
	}
	var wait sync.WaitGroup
	wait.Add(1)
	go func() {
		defer wait.Done()
		serve(listener, *upstream, limits{connectionTime: *connectionTime, maxConnections: *connections, proxy: *proxy})
	}()
	// The server keeps this program's standard input open while the pairing lasts.
	io.Copy(io.Discard, bufio.NewReader(stdin))
	listener.Close()
	wait.Wait()
	return nil
}

func main() {
	if err := run(os.Args[1:], os.Stdin, os.Stdout); err != nil {
		fmt.Fprintln(os.Stderr, "kerfkite-pendant-tls:", err)
		os.Exit(2)
	}
}

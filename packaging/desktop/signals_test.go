//go:build !windows

package main

import (
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"syscall"
	"testing"
	"time"
)

func until(t *testing.T, what string, holds func() bool) {
	t.Helper()
	for wait := 0; !holds(); wait++ {
		if wait == 500 {
			t.Fatal(what)
		}
		time.Sleep(20 * time.Millisecond)
	}
}

// chooseHardware answers the launcher's first page as its form does.
func chooseHardware(t *testing.T) {
	token := ""
	until(t, "the launcher's page did not open", func() bool {
		page, err := http.Get("http://" + address)
		if err != nil {
			return false
		}
		text, _ := io.ReadAll(page.Body)
		page.Body.Close()
		_, token, _ = strings.Cut(string(text), `name="token" value="`)
		return strings.Contains(string(text), "Choose your workshop") && len(token) > 48
	})
	choice := url.Values{"token": {token[:48]}, "action": {"launch"}, "hardware": {"yes"}, "interface": {"browser"}}
	request, _ := http.NewRequest("POST", "http://"+address+"/", strings.NewReader(choice.Encode()))
	request.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	request.Header.Set("Origin", "http://"+address)
	answer, err := http.DefaultClient.Do(request)
	if err != nil || answer.StatusCode != 200 {
		t.Fatal("the choice was refused", err)
	}
	answer.Body.Close()
}

// A session that ends stops the launcher with a signal. The server goes with it, or it would hold its port with
// nothing on the screen to quit it. It is told to end, not killed, so that it stops a connected machine first.
func TestEndedLauncherLeavesNoServer(t *testing.T) {
	if runtime.GOOS == "darwin" {
		t.Skip("the application's bundle is laid out otherwise")
	}
	dir := filepath.Join(t.TempDir(), "KerfKite Büro")
	data, started := filepath.Join(dir, "data"), filepath.Join(dir, "server.pid")
	server := "#!/bin/sh\necho $$ > \"" + started + "\"\ntrap 'echo told > \"$0.told\"; exit 0' TERM\necho KERFKITE_READY\nwhile :; do sleep 0.05; done\n"
	for name, text := range map[string]string{"kerfkite-studio": server, "static/index.html": "<!doctype html>", "bin/xdg-open": "#!/bin/sh\n", "data/x": ""} {
		path := filepath.Join(dir, name)
		if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(text), 0755); err != nil {
			t.Fatal(err)
		}
	}
	program := filepath.Join(dir, "KerfKite")
	build := exec.Command("go", "build", "-o", program, ".")
	build.Env = append(os.Environ(), "GO111MODULE=off", "CGO_ENABLED=0")
	if out, err := build.CombinedOutput(); err != nil {
		t.Fatalf("%v: %s", err, out)
	}
	if conn, err := net.Dial("tcp", address); err == nil {
		conn.Close()
		t.Skip("a launcher is running on this computer")
	}
	// The status the server would give, with a controller connected.
	status, err := net.Listen("tcp", strings.TrimSuffix(strings.TrimPrefix(studioURL, "http://"), "/"))
	if err != nil {
		t.Skip("a workstation server is running on this computer")
	}
	defer status.Close()
	go http.Serve(status, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { io.WriteString(w, `{"connected": true}`) }))
	for _, c := range []struct {
		signal   syscall.Signal
		hardware bool
	}{{syscall.SIGTERM, false}, {syscall.SIGHUP, false}, {syscall.SIGTERM, true}} {
		os.Remove(started)
		os.Remove(filepath.Join(dir, "kerfkite-studio.told"))
		preference := filepath.Join(data, "native-simulation")
		if c.hardware {
			os.Remove(preference)
		} else if err := os.WriteFile(preference, nil, 0600); err != nil {
			t.Fatal(err)
		}
		launcher := exec.Command(program)
		launcher.Env = append(os.Environ(), "HOME="+dir, "KERFKITE_DATA_DIR="+data, "PATH="+filepath.Join(dir, "bin")+":"+os.Getenv("PATH"))
		if err := launcher.Start(); err != nil {
			t.Fatal(err)
		}
		defer launcher.Process.Kill()
		if c.hardware {
			chooseHardware(t)
		}
		pid := 0
		until(t, "the server did not start", func() bool {
			text, _ := os.ReadFile(started)
			pid, _ = strconv.Atoi(strings.TrimSpace(string(text)))
			return pid > 0
		})
		defer syscall.Kill(pid, syscall.SIGKILL)
		time.Sleep(200 * time.Millisecond) // the launcher reads that the server is ready
		launcher.Process.Signal(c.signal)
		launcher.Wait()
		time.Sleep(200 * time.Millisecond)
		if _, err := os.Stat(filepath.Join(dir, "kerfkite-studio.told")); err != nil || syscall.Kill(pid, 0) == nil {
			t.Errorf("%+v: the server was not told to end, or stays: %v", c, err)
		}
	}
}

// A launcher that cannot use its folder says so: ended without a word, it would look as if nothing had been opened.
func TestFolderThatCannotBeUsedIsExplained(t *testing.T) {
	dir := t.TempDir()
	page, program := filepath.Join(dir, "page"), filepath.Join(dir, "KerfKite")
	for name, text := range map[string]string{"open": "#!/bin/sh\necho \"$1\" > \"" + page + "\"\n", "file": "", "folder/setup.log/x": ""} {
		path := filepath.Join(dir, name)
		if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(text), 0755); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.Symlink("open", filepath.Join(dir, "xdg-open")); err != nil {
		t.Fatal(err)
	}
	build := exec.Command("go", "build", "-o", program, ".")
	build.Env = append(os.Environ(), "GO111MODULE=off", "CGO_ENABLED=0")
	if out, err := build.CombinedOutput(); err != nil {
		t.Fatalf("%v: %s", err, out)
	}
	for _, data := range []string{filepath.Join(dir, "file", "data"), filepath.Join(dir, "folder")} {
		os.Remove(page)
		launcher := exec.Command(program)
		launcher.Env = append(os.Environ(), "HOME="+dir, "KERFKITE_DATA_DIR="+data, "PATH="+dir+":"+os.Getenv("PATH"))
		if err := launcher.Start(); err != nil {
			t.Fatal(err)
		}
		text := ""
		until(t, "nothing was said about "+data, func() bool {
			address, _ := os.ReadFile(page)
			answer, err := http.Get(strings.TrimSpace(string(address)))
			if err != nil {
				return false
			}
			defer answer.Body.Close()
			body, _ := io.ReadAll(answer.Body)
			text = string(body)
			return true
		})
		launcher.Process.Kill()
		launcher.Wait()
		if !strings.Contains(text, "cannot write to its folder "+data) {
			t.Errorf("%s", text)
		}
	}
}

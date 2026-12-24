// KerfKite desktop bootstrapper. Build with the Go standard library only.
package main

import (
	"bufio"
	"context"
	"crypto/rand"
	_ "embed"
	"encoding/json"
	"fmt"
	"html/template"
	"log"
	"net"
	"net/http"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"runtime"
	"sync"
	"syscall"
	"time"
)

//go:embed launcher.html
var page string

const address = "127.0.0.1:18764"
const studioURL = "http://127.0.0.1:18765/"

var form = template.Must(template.New("launcher").Parse(page))

type options struct{ hardware, desktop, remember bool }

type state struct {
	choices  chan options
	physical bool
	sync.Mutex
	phase, detail string
	note          string // what happened to the shortcuts the person asked for
	active        bool
	desktopOpen   bool
	automatic     bool
}

func (s *state) set(phase, detail string) {
	s.Lock()
	defer s.Unlock()
	s.phase, s.detail = phase, detail
}

func browser(url string) {
	var cmd *exec.Cmd
	switch runtime.GOOS {
	case "windows":
		cmd = exec.Command("rundll32.exe", "url.dll,FileProtocolHandler", url)
	case "darwin":
		cmd = exec.Command("open", url)
	default:
		cmd = exec.Command("xdg-open", url)
	}
	if err := cmd.Run(); err != nil {
		log.Print(err)
	}
}

// Keep one editable document window per launcher. Closing its window leaves the service running.
func (s *state) openDesktop(payload string, output *os.File) {
	s.Lock()
	defer s.Unlock()
	if s.phase != "Your workshop is ready" || s.desktopOpen {
		return
	}
	name := filepath.Join(payload, "kerfkite-native")
	switch runtime.GOOS {
	case "darwin":
		name = filepath.Join(payload, "..", "MacOS", "KerfKiteNative")
	case "windows":
		name = filepath.Join(payload, "KerfKiteNative.exe")
	}
	cmd := exec.Command(name, studioURL)
	cmd.Stdout, cmd.Stderr = output, output
	err := cmd.Start()
	if err != nil {
		if s.automatic {
			go browser("http://" + address)
		}
		fmt.Fprintln(output, err)
		s.detail = "The desktop window could not start. Choose Open in browser, or reinstall the desktop package."
		return
	}
	s.desktopOpen = true
	go func() {
		err := cmd.Wait()
		s.Lock()
		defer s.Unlock()
		s.desktopOpen = false
		if s.automatic {
			go browser("http://" + address)
		}
		if err != nil {
			fmt.Fprintln(output, err)
			s.detail = "The desktop window closed with an error. Choose Open in browser or check the desktop runtime in the installation guide."
		}
	}()
}

// choose waits for the workshop choice, or takes native simulation when the person asked for it next time.
func choose(ctx context.Context, s *state, automatic bool, showSetup func()) (options, error) {
	var choice options
	if automatic {
		choice = options{desktop: true}
	} else {
		s.set("Choose your workshop", "Start in simulation to design, preview and test your project.")
		showSetup()
		select {
		case <-ctx.Done():
			return choice, ctx.Err()
		case choice = <-s.choices:
		}
	}
	s.Lock()
	s.automatic = automatic
	s.Unlock()
	return choice, nil
}

func runStudio(ctx context.Context, s *state, payload, data string, output *os.File, showSetup func()) error {
	preference := filepath.Join(data, "native-simulation")
	// The workstation server is carried by the package: nothing to set up or download.
	server := nativeServer(payload)
	if server == "" {
		return fmt.Errorf("the application files are incomplete. Reinstall KerfKite")
	}
	_, prefErr := os.Stat(preference)
	choice, err := choose(ctx, s, prefErr == nil, showSetup)
	if err != nil {
		return err
	}
	s.set("Opening the workshop", "Starting Studio on this computer.")
	return serve(s, serverCommand(exec.CommandContext(ctx, server, nativeArguments(payload, choice.hardware)...)), choice, preference, payload, data, output)
}

// serverCommand is the workstation server, which is told to end when the launcher does: killed, it could not stop the
// machine first. Its input ends with the launcher, however that ends, and the server with its input.
func serverCommand(cmd *exec.Cmd) *exec.Cmd {
	input, err := cmd.StdinPipe()
	cmd.Cancel = func() error {
		if err == nil {
			input.Close()
		}
		return tellToEnd(cmd)
	}
	cmd.WaitDelay = 5 * time.Second
	return cmd
}

// serve runs the workstation server until it stops: the workshop is ready when it prints KERFKITE_READY.
func serve(s *state, cmd *exec.Cmd, choice options, preference, payload, data string, output *os.File) error {
	s.Lock()
	automatic := s.automatic
	s.Unlock()
	configure(cmd)
	cmd.Dir = data
	cmd.Stderr = output
	pipe, err := cmd.StdoutPipe()
	if err != nil {
		return err
	}
	if err = cmd.Start(); err != nil {
		return err
	}
	lines := bufio.NewScanner(pipe)
	for lines.Scan() {
		if lines.Text() == "KERFKITE_READY" {
			s.Lock()
			s.physical = choice.hardware
			s.Unlock()
			detail := "Simulation is active. Return to the launcher to reopen the window or quit."
			if choice.hardware {
				detail = "Controller access is enabled. Connect the machine explicitly in Studio."
			}
			if choice.remember && choice.desktop && !choice.hardware {
				if err := os.WriteFile(preference, []byte("simulation\n"), 0600); err != nil {
					fmt.Fprintln(output, err)
				}
			} else if !automatic {
				if err := os.Remove(preference); err != nil && !os.IsNotExist(err) {
					fmt.Fprintln(output, err)
				}
			}
			s.set("Your workshop is ready", detail)
			if choice.desktop {
				s.openDesktop(payload, output)
			}
		} else {
			fmt.Fprintln(output, lines.Text())
		}
	}
	if err = cmd.Wait(); err != nil {
		return fmt.Errorf("Studio could not run. Check whether port 18765 is already in use: %w", err)
	}
	return nil
}

func disconnected() bool {
	resp, err := (&http.Client{Timeout: 2 * time.Second}).Get(studioURL + "api/status")
	if err != nil {
		return false
	}
	defer resp.Body.Close()
	var info struct{ Connected *bool }
	return resp.StatusCode == 200 && json.NewDecoder(resp.Body).Decode(&info) == nil && info.Connected != nil && !*info.Connected
}

// explain shows for a minute, in the browser, why KerfKite cannot start: there is no window and no log to say it.
func explain(message string) {
	ln, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		return
	}
	go browser("http://" + ln.Addr().String())
	srv := &http.Server{ReadHeaderTimeout: 5 * time.Second, Handler: http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "text/plain; charset=utf-8")
		fmt.Fprint(w, message)
	})}
	time.AfterFunc(time.Minute, func() { srv.Close() })
	srv.Serve(ln)
}

// endings are the signals that end the launcher, and the workstation server with it: left behind, the server would hold
// its port and nothing on the screen could quit it. Told to end, it stops a machine that is connected first.
func endings() []os.Signal {
	ending := []os.Signal{os.Interrupt, syscall.SIGTERM}
	if !signal.Ignored(syscall.SIGHUP) { // as nohup starts it
		ending = append(ending, syscall.SIGHUP)
	}
	return ending
}

func main() {
	if stop, code := windowsStartup(os.Args[1:], runtime.GOOS == "windows", approvedWindowsClient, showWindowsRequirement); stop {
		os.Exit(code)
	}
	ex, err := os.Executable()
	if err != nil {
		return
	}
	payload := filepath.Dir(ex)
	program := ex
	if resolved, e := filepath.EvalSymlinks(ex); e == nil {
		program = resolved
	}
	userHome, _ := os.UserHomeDir()
	spots := findPlaces(runtime.GOOS, program, userHome, os.Getenv)
	if runtime.GOOS == "darwin" {
		payload = filepath.Join(payload, "..", "Resources")
	}
	home, noHome := os.UserConfigDir()
	data := filepath.Join(home, "KerfKite Studio")
	if runtime.GOOS == "windows" && os.Getenv("LOCALAPPDATA") != "" {
		data = filepath.Join(os.Getenv("LOCALAPPDATA"), "KerfKite Studio", "Data")
	}
	if custom := os.Getenv("KERFKITE_DATA_DIR"); custom != "" && filepath.IsAbs(custom) {
		data, noHome = custom, nil
	}
	if noHome != nil {
		explain("KerfKite cannot start because this computer does not say where your settings are kept: " + noHome.Error())
		return
	}
	unwritable := func(err error) {
		explain("KerfKite cannot start because it cannot write to its folder " + data + " (" + err.Error() + "). Check the folder's permissions and the free space on its disk, then open KerfKite again.")
	}
	if err = os.MkdirAll(data, 0700); err != nil {
		unwritable(err)
		return
	}
	ln, err := net.Listen("tcp4", address)
	if err != nil {
		client := http.Client{Timeout: time.Second, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
		resp, e := client.Get("http://" + address + "/identity")
		if e == nil {
			defer resp.Body.Close()
			if resp.Header.Get("KerfKite-Launcher") == "1" {
				browser("http://" + address)
				return
			}
		}
		// Report a launcher port conflict in the browser without starting another installer.
		explain("KerfKite cannot start because port 18764 is in use. Close the other application and open KerfKite again.")
		return
	}
	ctx, cancel := signal.NotifyContext(context.Background(), endings()...)
	defer cancel()
	logfile := filepath.Join(data, "setup.log")
	output, err := os.OpenFile(logfile, os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0600)
	if err != nil {
		ln.Close()
		unwritable(err)
		return
	}
	defer output.Close()
	spots.refresh(output)
	// The shortcut choices appear with the first workshop choice, then as buttons.
	offered := filepath.Join(data, "shortcuts-offered")
	var secret [24]byte
	if _, err = rand.Read(secret[:]); err != nil {
		return
	}
	token := fmt.Sprintf("%x", secret[:])
	st := &state{choices: make(chan options, 1), phase: "Starting KerfKite"}
	var worker sync.WaitGroup
	start := func() {
		st.Lock()
		if st.active {
			st.Unlock()
			return
		}
		st.active = true
		st.phase = "Starting KerfKite"
		st.Unlock()
		worker.Add(1)
		go func() {
			defer worker.Done()
			var setupOnce sync.Once
			showSetup := func() { setupOnce.Do(func() { go browser("http://" + address) }) }
			err := runStudio(ctx, st, payload, data, output, showSetup)
			if err != nil && ctx.Err() == nil {
				showSetup()
			}
			st.Lock()
			defer st.Unlock()
			st.active = false
			st.physical = false
			if err != nil {
				fmt.Fprintln(output, err)
				st.phase = "Setup needs attention"
				st.detail = err.Error()
			} else {
				st.phase = "Studio has stopped"
				st.detail = "Choose Retry to reopen."
			}
		}()
	}
	mux := http.NewServeMux()
	mux.HandleFunc("/identity", func(w http.ResponseWriter, r *http.Request) { w.Header().Set("KerfKite-Launcher", "1") })
	mux.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/" {
			http.NotFound(w, r)
			return
		}
		if r.Method == "POST" {
			if r.Header.Get("Origin") != "http://"+address || r.FormValue("token") != token {
				http.Error(w, "Reload the launcher.", 403)
				return
			}
			switch r.FormValue("action") {
			case "launch":
				st.Lock()
				launched := st.phase == "Choose your workshop"
				if launched {
					st.phase = "Opening the workshop"
					st.choices <- options{hardware: r.FormValue("hardware") == "yes", desktop: r.FormValue("interface") == "native", remember: r.FormValue("remember") == "yes"}
				}
				st.Unlock()
				if launched && r.FormValue("shortcuts") == "offered" {
					st.addShortcuts(spots, r.FormValue("menu") == "yes", r.FormValue("icon") == "yes", output)
					if err := os.WriteFile(offered, []byte("asked\n"), 0600); err != nil {
						fmt.Fprintln(output, err)
					}
				}
			case "add-menu":
				st.addShortcuts(spots, true, false, output)
			case "add-icon":
				st.addShortcuts(spots, false, true, output)
			case "show-volume":
				if volume := spots.offers().Volume; volume != "" {
					if err := exec.Command("open", volume).Start(); err != nil {
						fmt.Fprintln(output, err)
					}
				}
			case "setup-next":
				err := os.Remove(filepath.Join(data, "native-simulation"))
				if err != nil && !os.IsNotExist(err) {
					http.Error(w, "Could not save the startup preference", 500)
					return
				}
				st.Lock()
				st.detail = "Setup will open the next time you start KerfKite."
				st.Unlock()
			case "desktop":
				st.openDesktop(payload, output)
			case "quit":
				st.Lock()
				if st.desktopOpen {
					st.Unlock()
					http.Error(w, "Close the desktop document window first, then return here to quit KerfKite.", 409)
					return
				}
				physical := st.physical
				st.Unlock()
				if physical && !disconnected() {
					http.Error(w, "Disconnect the controller in Studio before quitting, then return to the launcher.", 409)
					return
				}

				fmt.Fprint(w, "KerfKite is closing. You can close this tab.")
				go cancel()
				return
			case "retry":
				start()
			default:
				http.Error(w, "Unknown action", 400)
				return
			}
			http.Redirect(w, r, "/", 303)
			return
		}
		if r.Method != "GET" {
			http.Error(w, "Unsupported method", 405)
			return
		}
		shortcuts, first := spots.offers(), !exists(offered)
		st.Lock()
		defer st.Unlock()
		form.Execute(w, map[string]any{"Phase": st.phase, "Detail": st.detail, "Active": st.active, "Choose": st.phase == "Choose your workshop", "Ready": st.phase == "Your workshop is ready", "Token": token, "Studio": studioURL, "Log": logfile, "Offers": shortcuts, "First": first, "Note": st.note, "Step": stepInstalled(payload)})
	})
	srv := &http.Server{ReadHeaderTimeout: 5 * time.Second, Handler: http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Host != address {
			http.Error(w, "Local access only", 403)
			return
		}
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("X-Frame-Options", "DENY")
		// same-origin, not no-referrer: under no-referrer a browser sends "Origin: null" with the launcher's own
		// form posts, and the Origin check above then refuses every button.
		w.Header().Set("Referrer-Policy", "same-origin")
		w.Header().Set("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'")
		r.Body = http.MaxBytesReader(w, r.Body, 2048)
		mux.ServeHTTP(w, r)
	})}
	start()
	go func() {
		<-ctx.Done()
		stop, done := context.WithTimeout(context.Background(), 3*time.Second)
		defer done()
		srv.Shutdown(stop)
	}()
	srv.Serve(ln)
	cancel()
	worker.Wait()
}

//go:build !windows

package main

import (
	"os/exec"
	"syscall"
	"time"
)

func configure(cmd *exec.Cmd) {}

// serverCommand is the workstation server, which is told to end when the launcher does. Killed, it could not stop the
// machine first.
func serverCommand(cmd *exec.Cmd) *exec.Cmd {
	cmd.Cancel = func() error { return cmd.Process.Signal(syscall.SIGTERM) }
	cmd.WaitDelay = 5 * time.Second
	return cmd
}

func approvedWindowsClient() bool { return false }
func showWindowsRequirement()     {}

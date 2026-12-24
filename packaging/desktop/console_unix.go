//go:build !windows

package main

import (
	"os/exec"
	"syscall"
)

func configure(cmd *exec.Cmd) {}

func tellToEnd(cmd *exec.Cmd) error { return cmd.Process.Signal(syscall.SIGTERM) }

func approvedWindowsClient() bool { return false }
func showWindowsRequirement()     {}

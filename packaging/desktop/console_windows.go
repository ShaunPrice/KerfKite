package main

import (
	"os/exec"
	"syscall"
)

func configure(cmd *exec.Cmd) { cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true} }

// tellToEnd has no signal to send on Windows: the server ends with its input.
func tellToEnd(cmd *exec.Cmd) error { return nil }

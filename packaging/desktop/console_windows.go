package main

import (
	"os/exec"
	"syscall"
)

func configure(cmd *exec.Cmd) { cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true} }

// serverCommand is the workstation server. Windows has no way to ask a program without a window to end.
func serverCommand(cmd *exec.Cmd) *exec.Cmd { return cmd }

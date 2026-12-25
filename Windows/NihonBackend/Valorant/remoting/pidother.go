//go:build !windows

package remoting

func clientPID(string) uint32 { return 0 }

//go:build windows

package remoting

import (
	"encoding/binary"
	"net"
	"strconv"
	"syscall"
	"unsafe"
)

var getExtendedTCPTable = syscall.NewLazyDLL("iphlpapi.dll").NewProc("GetExtendedTcpTable")

// clientPID returns the process owning the client end of a loopback
// connection, or 0 if it cannot be determined.
func clientPID(remoteAddr string) uint32 {
	_, portText, err := net.SplitHostPort(remoteAddr)
	if err != nil {
		return 0
	}
	port, err := strconv.Atoi(portText)
	if err != nil {
		return 0
	}
	const afInet, tcpTableOwnerPidAll = 2, 5
	size := uint32(64 * 1024)
	for try := 0; try < 3; try++ {
		buf := make([]byte, size)
		ret, _, _ := getExtendedTCPTable.Call(uintptr(unsafe.Pointer(&buf[0])), uintptr(unsafe.Pointer(&size)), 0, afInet, tcpTableOwnerPidAll, 0)
		if ret == uintptr(syscall.ERROR_INSUFFICIENT_BUFFER) {
			size += 4096
			continue
		}
		if ret != 0 {
			return 0
		}
		// DWORD count, then 24-byte rows: state, local addr, local port,
		// remote addr, remote port, pid. Ports are in network byte order.
		n := int(binary.LittleEndian.Uint32(buf))
		for i := 0; i < n && 4+(i+1)*24 <= len(buf); i++ {
			row := buf[4+i*24:]
			if int(binary.BigEndian.Uint16(row[8:])) == port {
				if pid := binary.LittleEndian.Uint32(row[20:]); pid != 0 {
					return pid
				}
			}
		}
		return 0
	}
	return 0
}

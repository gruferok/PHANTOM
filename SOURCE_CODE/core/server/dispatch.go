package main

import (
	"ThroneCore/gen"
	"context"
	"encoding/binary"
	"fmt"
	"io"
	"log"
	"net"
	runtimeDebug "runtime/debug"
	"sync"

	"google.golang.org/protobuf/proto"
)

var globalServer = &server{}

// runDispatch reads request frames and dispatches each to its own goroutine.
// Request:  [uint32 reqId][uint16 methodLen][method][uint32 payloadLen][payload]
// Response: [uint32 reqId][uint8 status][uint32 dataLen][data]   (little-endian)
func runDispatch(conn net.Conn) {
	defer func() {
		conn.Close()
		// The GUI is gone: the box dies with it, but only after the DNS hook,
		// the extra process and the Xray generations are undone.
		emergencyExit(0, "IPC connection dropped, exiting")
	}()

	var writeMu sync.Mutex

	writeResponse := func(reqId uint32, status uint8, data []byte) {
		writeMu.Lock()
		defer writeMu.Unlock()
		if err := writeFrame(conn, reqId, status, data); err != nil {
			// The peer already consumed a header announcing N bytes, so anything written
			// after a torn frame is read as the tail of this one. There is no resync on
			// this stream: drop the connection and let the deferred exit run.
			conn.Close()
		}
	}

	for {
		// Read reqId (uint32 LE)
		var reqId uint32
		if err := binary.Read(conn, binary.LittleEndian, &reqId); err != nil {
			return
		}

		// Read method name length (uint16 LE)
		var methodLen uint16
		if err := binary.Read(conn, binary.LittleEndian, &methodLen); err != nil {
			return
		}

		// Read method name
		methodBytes := make([]byte, methodLen)
		if _, err := io.ReadFull(conn, methodBytes); err != nil {
			return
		}

		// Read payload length (uint32 LE)
		var payloadLen uint32
		if err := binary.Read(conn, binary.LittleEndian, &payloadLen); err != nil {
			return
		}

		// Read payload
		payload := make([]byte, payloadLen)
		if _, err := io.ReadFull(conn, payload); err != nil {
			return
		}

		// Dispatch concurrently so long-running calls don't block the reader.
		go func(id uint32, method string, pl []byte) {
			// main()'s recover only covers the main goroutine, so without this
			// one bad request takes the whole core down.
			defer func() {
				if r := recover(); r != nil {
					log.Printf("panic in %s: %v\n%s", method, r, runtimeDebug.Stack())
					writeResponse(id, 1, []byte(fmt.Sprintf("core panic in %s: %v", method, r)))
				}
			}()
			respData, dispatchErr := dispatch(method, pl)
			if dispatchErr != nil {
				writeResponse(id, 1, []byte(dispatchErr.Error()))
			} else {
				writeResponse(id, 0, respData)
			}
		}(reqId, string(methodBytes), payload)
	}
}

// writeFrame writes one response frame — [reqId][status][dataLen][data], little-endian —
// as a single write. Writing the header and the body separately lets a short or failed
// second write leave a header behind with fewer bytes than it announces; the client then
// consumes the *next* frame's bytes as this frame's body and never recovers (V2-102).
func writeFrame(conn net.Conn, reqId uint32, status uint8, data []byte) error {
	frame := make([]byte, 9+len(data))
	binary.LittleEndian.PutUint32(frame[0:], reqId)
	frame[4] = status
	binary.LittleEndian.PutUint32(frame[5:], uint32(len(data)))
	copy(frame[9:], data)

	for len(frame) > 0 { // io.Writer may accept less than the whole buffer
		n, err := conn.Write(frame)
		frame = frame[n:]
		if err != nil {
			return err
		}
		if n == 0 {
			return io.ErrShortWrite
		}
	}
	return nil
}

type handlerFn func(context.Context, []byte) ([]byte, error)

// handle adapts a typed server method to the wire: unmarshal, call, marshal.
// PReq pins Req to the pointer type the generated code implements proto.Message on.
func handle[Req any, PReq interface {
	*Req
	proto.Message
}, Resp proto.Message](fn func(context.Context, PReq) (Resp, error)) handlerFn {
	return func(ctx context.Context, payload []byte) ([]byte, error) {
		req := PReq(new(Req))
		if err := proto.Unmarshal(payload, req); err != nil {
			return nil, err
		}
		resp, err := fn(ctx, req)
		if err != nil {
			return nil, err
		}
		return proto.Marshal(resp)
	}
}

// The whole RPC surface. Request types are inferred from each method signature.
var handlers = map[string]handlerFn{
	"Start":               handle(globalServer.Start),
	"Stop":                handle(globalServer.Stop),
	"CheckConfig":         handle(globalServer.CheckConfig),
	"Test":                handle(globalServer.Test),
	"StopTest":            handle(globalServer.StopTest),
	"QueryURLTest":        handle(globalServer.QueryURLTest),
	"IPTest":              handle(globalServer.IPTest),
	"QueryIPTest":         handle(globalServer.QueryIPTest),
	"ServiceTest":         handle(globalServer.ServiceTest),
	"QueryServiceTest":    handle(globalServer.QueryServiceTest),
	"QueryStats":          handle(globalServer.QueryStats),
	"QueryConnections":    handle(globalServer.QueryConnections),
	"QueryAutoSelectors":  handle(globalServer.QueryAutoSelectors),
	"AutoSelectorAction":  handle(globalServer.AutoSelectorAction),
	"IsPrivileged":        handle(globalServer.IsPrivileged),
	"SetSystemDNS":        handle(globalServer.SetSystemDNS),
	"GetDefaultInterface": handle(globalServer.GetDefaultInterface),
	"SpeedTest":           handle(globalServer.SpeedTest),
	"QuerySpeedTest":      handle(globalServer.QuerySpeedTest),
	"QueryCountryTest":    handle(globalServer.QueryCountryTest),
	"GenWgKeyPair":        handle(globalServer.GenWgKeyPair),
	// v2: hot swap
	"SwapOutbounds": handle(globalServer.SwapOutbounds),
	"ReplaceRules":  handle(globalServer.ReplaceRules),
	// session checks
	"BrowserCookies": handle(globalServer.BrowserCookies),
}

func dispatch(methodName string, payload []byte) ([]byte, error) {
	h, found := handlers[methodName]
	if !found {
		return nil, fmt.Errorf("unknown method: %s", methodName)
	}
	return h(context.Background(), payload)
}

// The wire path goes through the table above, not gRPC; keep the interface honest.
var _ gen.LibcoreServiceServer = globalServer

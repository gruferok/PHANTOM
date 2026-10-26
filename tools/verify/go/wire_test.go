// Package wire reproduces the frame header of SOURCE_CODE/core/server/dispatch.go
// exactly as it is written today, and the same reader with the guards the plan
// proposes (FIX_PLAN_2026-10-25/06-CORE-GO.md, V-C04). Everything here is stdlib
// only, so it runs with any Go toolchain and downloads nothing.
package wire

import (
	"bytes"
	"encoding/binary"
	"io"
	"sync"
	"sync/atomic"
	"testing"
)

const (
	maxMethodLen  = 1 << 12 // V-C04: a method name is a known, short identifier
	maxPayloadLen = 8 << 20 // V-C04: the same ceiling the phone applies to a bundle
)

type frame struct {
	reqID   uint32
	method  string
	payload []byte
}

type wireError string

func (e wireError) Error() string { return string(e) }

const (
	errBadMethodLen  = wireError("method name too long")
	errBadPayloadLen = wireError("payload too large")
)

// readOld is dispatch.go as it stands: [uint32 reqId][uint16 methodLen][method][uint32 payloadLen][payload].
func readOld(r io.Reader) (frame, error) {
	var f frame
	if err := binary.Read(r, binary.LittleEndian, &f.reqID); err != nil {
		return f, err
	}
	var methodLen uint16
	if err := binary.Read(r, binary.LittleEndian, &methodLen); err != nil {
		return f, err
	}
	methodBytes := make([]byte, methodLen)
	if _, err := io.ReadFull(r, methodBytes); err != nil {
		return f, err
	}
	var payloadLen uint32
	if err := binary.Read(r, binary.LittleEndian, &payloadLen); err != nil {
		return f, err
	}
	payload := make([]byte, payloadLen)
	if _, err := io.ReadFull(r, payload); err != nil {
		return f, err
	}
	f.method, f.payload = string(methodBytes), payload
	return f, nil
}

// readNew is the header with both guards from the plan: the length is read as
// uint32 (matching the writer) and bounds-checked before anything is allocated.
func readNew(r io.Reader) (frame, error) {
	var f frame
	if err := binary.Read(r, binary.LittleEndian, &f.reqID); err != nil {
		return f, err
	}
	var methodLen uint32
	if err := binary.Read(r, binary.LittleEndian, &methodLen); err != nil {
		return f, err
	}
	if methodLen == 0 || methodLen > maxMethodLen {
		return f, errBadMethodLen
	}
	methodBytes := make([]byte, methodLen)
	if _, err := io.ReadFull(r, methodBytes); err != nil {
		return f, err
	}
	var payloadLen uint32
	if err := binary.Read(r, binary.LittleEndian, &payloadLen); err != nil {
		return f, err
	}
	if payloadLen > maxPayloadLen {
		return f, errBadPayloadLen
	}
	payload := make([]byte, payloadLen)
	if _, err := io.ReadFull(r, payload); err != nil {
		return f, err
	}
	f.method, f.payload = string(methodBytes), payload
	return f, nil
}

func encode(reqID uint32, method []byte, payload []byte) []byte {
	var buf bytes.Buffer
	binary.Write(&buf, binary.LittleEndian, reqID)
	binary.Write(&buf, binary.LittleEndian, uint32(len(method))) // sender: uint32
	buf.Write(method)
	binary.Write(&buf, binary.LittleEndian, uint32(len(payload)))
	buf.Write(payload)
	return append([]byte(nil), buf.Bytes()...)
}

// TestMethodLenWrapsOnTheWire is the defect behind V-C04: the reader takes a
// uint16 while the length is a uint32 on the wire. A 65536-byte method name is
// therefore read as zero bytes, and the reader goes on to read the method bytes
// as the payload length: the frame is silently desynchronised, not rejected.
func TestMethodLenWrapsOnTheWire(t *testing.T) {
	// 65536 = 0x10000: wraps to 0 in uint16. The four leading zero bytes are
	// there so the reader, now reading the method body as a payload length,
	// sees a small number instead of allocating a gigabyte.
	method := append([]byte{0, 0, 0, 2}, bytes.Repeat([]byte("A"), 1<<16-4)...)
	data := encode(7, method, []byte("body"))

	r := bytes.NewReader(data)
	f, err := readOld(r)
	if err != nil {
		t.Fatalf("old reader failed instead of desynchronising: %v", err)
	}
	// uint16 field = low 16 bits of 0x00010000 = 0, then the reader takes the
	// next four bytes as the payload length (0x00000001), i.e. one byte of the
	// method body — the frame is off by (65536 - 6) bytes from here on.
	if len(f.method) != 0 || len(f.payload) != 1 {
		t.Fatalf("expected the wrapped frame (empty method, 1-byte payload), got method=%d payload=%d",
			len(f.method), len(f.payload))
	}
	if r.Len() == 0 {
		t.Fatal("frame was consumed exactly; expected leftover bytes proving the desync")
	}
	t.Logf("old reader: method=%q payload=%q, %d bytes of the frame left unconsumed — desynchronised, no error",
		f.method, f.payload, r.Len())

	if _, err := readNew(bytes.NewReader(data)); err != errBadMethodLen {
		t.Fatalf("guard did not reject a 65536-byte method name: got %v", err)
	}
}

// TestPayloadLenFromWireIsUnbounded is the allocation half of V-C04: a uint32
// length from the wire goes straight into make(). The guard's ceiling is what is
// asserted here; a 0xFFFFFFFF frame is never fed to make() on purpose.
func TestPayloadLenFromWireIsUnbounded(t *testing.T) {
	header := func(method string, declared uint32) []byte {
		var buf bytes.Buffer
		binary.Write(&buf, binary.LittleEndian, uint32(1))
		binary.Write(&buf, binary.LittleEndian, uint32(len(method)))
		buf.WriteString(method)
		binary.Write(&buf, binary.LittleEndian, declared)
		return append([]byte(nil), buf.Bytes()...)
	}

	if _, err := readNew(bytes.NewReader(header("Test", maxPayloadLen+1))); err != errBadPayloadLen {
		t.Fatalf("guard did not reject an oversized payload length: got %v", err)
	}

	var ok bytes.Buffer
	ok.Write(header("Test", 2))
	ok.WriteString("hi")
	f, err := readNew(bytes.NewReader(ok.Bytes()))
	if err != nil || f.method != "Test" || string(f.payload) != "hi" {
		t.Fatalf("valid frame rejected or misparsed: %v %q %q", err, f.method, f.payload)
	}
}

// TestGoroutinePerRequestIsUnbounded is the third half of V-C04: every frame
// starts its own goroutine with no cap, so a client that pipelines frames costs
// the process one stack (and one queued request) per frame. The plan replaces
// it with a fixed worker set; this asserts both shapes concretely.
func TestGoroutinePerRequestIsUnbounded(t *testing.T) {
	const (
		requests = 20000
		workers  = 8
	)

	var unbounded int64
	release := make(chan struct{})
	var started, done1 sync.WaitGroup
	started.Add(requests)
	done1.Add(requests)
	for i := 0; i < requests; i++ {
		go func() {
			atomic.AddInt64(&unbounded, 1)
			started.Done()
			<-release
			done1.Done()
		}()
	}
	started.Wait()
	if got := atomic.LoadInt64(&unbounded); got != requests {
		t.Fatalf("expected %d concurrently live goroutines, got %d", requests, got)
	}
	close(release)
	done1.Wait()

	queue := make(chan func(), workers*2)
	var live, peak int64
	var wg sync.WaitGroup
	for w := 0; w < workers; w++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for job := range queue {
				n := atomic.AddInt64(&live, 1)
				for {
					p := atomic.LoadInt64(&peak)
					if n <= p || atomic.CompareAndSwapInt64(&peak, p, n) {
						break
					}
				}
				job()
				atomic.AddInt64(&live, -1)
			}
		}()
	}
	var done2 sync.WaitGroup
	done2.Add(requests)
	for i := 0; i < requests; i++ {
		queue <- func() { done2.Done() }
	}
	done2.Wait()
	close(queue)
	wg.Wait()
	if peak > workers {
		t.Fatalf("bounded worker set exceeded its size: %d > %d", peak, workers)
	}
	if peak == 0 {
		t.Fatal("no job ever ran")
	}
	t.Logf("bounded set: %d workers, %d requests, peak parallelism %d", workers, requests, peak)
}

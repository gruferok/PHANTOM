package main

import (
	"encoding/binary"
	"errors"
	"io"
	"net"
	"testing"
	"time"
)

// chunkConn accepts at most `chunk` bytes per Write and returns (n, nil) for the rest,
// which is what a real transport does when its buffer is nearly full. The old code
// ignored both n and the second error, so a frame could be announced and then truncated.
type chunkConn struct {
	net.Conn
	chunk  int
	buf    []byte
	failOn int // if > 0, fail the write that would start at this offset
}

func (c *chunkConn) Write(p []byte) (int, error) {
	if c.failOn > 0 && len(c.buf) >= c.failOn {
		return 0, errors.New("write failed")
	}
	n := len(p)
	if c.chunk > 0 && n > c.chunk {
		n = c.chunk
	}
	c.buf = append(c.buf, p[:n]...)
	return n, nil
}

func (c *chunkConn) Close() error                     { return nil }
func (c *chunkConn) LocalAddr() net.Addr              { return fakeAddr{} }
func (c *chunkConn) RemoteAddr() net.Addr             { return fakeAddr{} }
func (c *chunkConn) SetDeadline(time.Time) error      { return nil }
func (c *chunkConn) SetReadDeadline(time.Time) error  { return nil }
func (c *chunkConn) SetWriteDeadline(time.Time) error { return nil }

type fakeAddr struct{}

func (fakeAddr) Network() string { return "test" }
func (fakeAddr) String() string  { return "test" }

func decodeFrame(t *testing.T, frame []byte) (reqId uint32, status uint8, data []byte) {
	t.Helper()
	if len(frame) < 9 {
		t.Fatalf("frame is %d bytes, shorter than the 9-byte header", len(frame))
	}
	reqId = binary.LittleEndian.Uint32(frame[0:])
	status = frame[4]
	n := binary.LittleEndian.Uint32(frame[5:])
	if int(n) != len(frame)-9 {
		t.Fatalf("header announces %d data bytes, frame carries %d", n, len(frame)-9)
	}
	return reqId, status, frame[9:]
}

// V2-102. The frame must arrive whole even when the transport accepts a few bytes at a
// time. Under the old two-write version this buffer held only the first `chunk` bytes:
// a header promising more than was ever sent.
func TestFrameSurvivesShortWrites(t *testing.T) {
	conn := &chunkConn{chunk: 3}
	payload := []byte("hello")

	if err := writeFrame(conn, 7, 1, payload); err != nil {
		t.Fatalf("writeFrame: %v", err)
	}

	reqId, status, data := decodeFrame(t, conn.buf)
	if reqId != 7 || status != 1 || string(data) != "hello" {
		t.Fatalf("frame decoded as reqId=%d status=%d data=%q", reqId, status, data)
	}
}

// A connection that dies mid-frame must be reported, not swallowed: the caller closes the
// connection on error, which is the only resynchronisation available on this stream.
func TestFrameWriteErrorIsReported(t *testing.T) {
	conn := &chunkConn{chunk: 3, failOn: 9} // header goes through, body does not
	if err := writeFrame(conn, 1, 0, []byte("payload")); err == nil {
		t.Fatal("writeFrame returned nil after a failed body write")
	}
}

// A writer that reports zero progress without an error would spin forever.
func TestFrameZeroProgressIsAnError(t *testing.T) {
	conn := &stuckConn{}
	if err := writeFrame(conn, 1, 0, []byte("x")); !errors.Is(err, io.ErrShortWrite) {
		t.Fatalf("got %v, want io.ErrShortWrite", err)
	}
}

type stuckConn struct{ net.Conn }

func (stuckConn) Write(p []byte) (int, error)      { return 0, nil }
func (stuckConn) Close() error                     { return nil }
func (stuckConn) LocalAddr() net.Addr              { return fakeAddr{} }
func (stuckConn) RemoteAddr() net.Addr             { return fakeAddr{} }
func (stuckConn) SetDeadline(time.Time) error      { return nil }
func (stuckConn) SetReadDeadline(time.Time) error  { return nil }
func (stuckConn) SetWriteDeadline(time.Time) error { return nil }

// The empty payload is a legitimate frame (status-only response), and it must not be
// confused with "nothing written".
func TestEmptyPayloadFrame(t *testing.T) {
	conn := &chunkConn{chunk: 2}
	if err := writeFrame(conn, 9, 0, nil); err != nil {
		t.Fatalf("writeFrame: %v", err)
	}
	if len(conn.buf) != 9 {
		t.Fatalf("frame is %d bytes, want 9", len(conn.buf))
	}
	reqId, status, data := decodeFrame(t, conn.buf)
	if reqId != 9 || status != 0 || len(data) != 0 {
		t.Fatalf("decoded reqId=%d status=%d data=%q", reqId, status, data)
	}
}

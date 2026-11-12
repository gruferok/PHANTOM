package phantomcore

import (
	"regexp"

	"github.com/sagernet/sing-box/log"
)

// LogSink receives the core's log lines. level is one of the LogLevel* values.
type LogSink interface {
	Log(level int32, line string)
}

const (
	LogLevelPanic = int32(log.LevelPanic)
	LogLevelFatal = int32(log.LevelFatal)
	LogLevelError = int32(log.LevelError)
	LogLevelWarn  = int32(log.LevelWarn)
	LogLevelInfo  = int32(log.LevelInfo)
	LogLevelDebug = int32(log.LevelDebug)
	LogLevelTrace = int32(log.LevelTrace)
)

var ansiEscape = regexp.MustCompile(`\x1b\[[0-9;]*m`)

// logWriter is the log.PlatformWriter over a LogSink. sing-box hands platform
// writers every line whatever the configured level, and coloured, so both are
// dealt with here instead of across the bridge.
type logWriter struct {
	sink    LogSink
	factory log.Factory
}

var _ log.PlatformWriter = (*logWriter)(nil)

// attachLogSink connects sink to the box's log, the way libbox's command server
// receives it (log.ObservableFactory.AttachPlatformWriter).
func attachLogSink(factory log.Factory, sink LogSink) {
	observable, ok := factory.(log.ObservableFactory)
	if !ok || sink == nil {
		return
	}
	observable.AttachPlatformWriter(&logWriter{sink: sink, factory: factory})
}

func (w *logWriter) WriteMessage(level log.Level, message string) {
	if level > w.factory.Level() {
		return
	}
	w.sink.Log(int32(level), ansiEscape.ReplaceAllString(message, ""))
}

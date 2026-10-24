package phantomcore

import (
	"bytes"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"testing"

	"github.com/sagernet/sing-box/common/srs"
	C "github.com/sagernet/sing-box/constant"
	"github.com/sagernet/sing-box/option"
)

// The generator's golden configs (mobile/config/src/test/resources/golden) must pass the
// core's own Check: sing-box configs with their rule_set paths pointed at a real (empty)
// binary rule set, since Check loads local rule sets; and each XHTTP server's Xray part
// (<name>.xray.json) as the Xray config next to an empty sing-box one.
func TestGoldenConfigsPassCheck(t *testing.T) {
	files, _ := filepath.Glob("../../../../mobile/config/src/test/resources/golden/*.json")
	if len(files) == 0 {
		t.Skip("no golden files")
	}
	ruleSet := emptyRuleSetFile(t)
	rulePath := regexp.MustCompile(`"path":"[^"]*\.srs"`)
	for _, f := range files {
		b, err := os.ReadFile(f)
		if err != nil {
			t.Fatal(err)
		}
		name := filepath.Base(f)
		if strings.HasSuffix(name, ".xray.json") {
			err = Check("{}", string(b))
		} else {
			config := rulePath.ReplaceAllString(string(b), `"path":`+strconv.Quote(ruleSet))
			err = Check(config, "")
		}
		if err != nil {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func emptyRuleSetFile(t *testing.T) string {
	var buffer bytes.Buffer
	if err := srs.Write(&buffer, option.PlainRuleSet{}, C.RuleSetVersionCurrent); err != nil {
		t.Fatal(err)
	}
	path := filepath.Join(t.TempDir(), "empty.srs")
	if err := os.WriteFile(path, buffer.Bytes(), 0o644); err != nil {
		t.Fatal(err)
	}
	return path
}

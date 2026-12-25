package remoting

import (
	"strings"
)

func extractXMPPStanza(src, tag string) (stanza, rest string, ok bool) {
	openPrefix := "<" + tag
	idx := strings.Index(src, openPrefix)
	if idx == -1 {
		return "", src, false
	}
	afterPrefix := idx + len(openPrefix)
	if afterPrefix < len(src) {
		ch := src[afterPrefix]
		if ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '>' && ch != '/' {
			return "", src, false
		}
	}
	gt := strings.IndexByte(src[idx:], '>')
	if gt == -1 {
		return "", src, false
	}
	openEnd := idx + gt
	if openEnd > idx && src[openEnd-1] == '/' {
		return src[idx : openEnd+1], src[:idx] + src[openEnd+1:], true
	}
	closeTag := "</" + tag + ">"
	closeIdx := strings.Index(src[openEnd+1:], closeTag)
	if closeIdx == -1 {
		return "", src, false
	}
	end := openEnd + 1 + closeIdx + len(closeTag)
	return src[idx:end], src[:idx] + src[end:], true
}

func xmppAttr(stanza, name string) string {
	for _, quote := range []byte{'\'', '"'} {
		needle := name + "=" + string(quote)
		idx := strings.Index(stanza, needle)
		if idx == -1 {
			continue
		}
		start := idx + len(needle)
		end := strings.IndexByte(stanza[start:], quote)
		if end != -1 {
			return stanza[start : start+end]
		}
	}
	return ""
}

func xmppInnerText(stanza, tag string) string {
	open := "<" + tag + ">"
	close := "</" + tag + ">"
	i := strings.Index(stanza, open)
	if i == -1 {
		return ""
	}
	start := i + len(open)
	j := strings.Index(stanza[start:], close)
	if j == -1 {
		return ""
	}
	return stanza[start : start+j]
}

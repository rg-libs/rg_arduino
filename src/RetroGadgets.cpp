#include "RetroGadgets.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static char readFlashChar(const __FlashStringHelper* p, size_t i) {
#if defined(pgm_read_byte)
	return (char)pgm_read_byte(reinterpret_cast<const char*>(p) + i);
#else
	return reinterpret_cast<const char*>(p)[i];
#endif
}

static long roundToLong(double n) {
	if (n >= (double)LONG_MAX) return LONG_MAX;
	if (n <= (double)LONG_MIN) return LONG_MIN;
	return (long)(n < 0 ? n - 0.5 : n + 0.5);
}

static int hexVal(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

// ---------------------------------------------------------------------------
// RGValue, RGMessage
// ---------------------------------------------------------------------------

double RGValue::asNumber() const {
	if (_type == RG_NUMBER) return _u.n;
	if (_type == RG_BOOL) return _u.b ? 1 : 0;
	return 0;
}

long RGValue::asLong() const {
	return roundToLong(asNumber());
}

int RGValue::asInt() const {
	long l = asLong();
	if (l > INT_MAX) return INT_MAX;
	if (l < INT_MIN) return INT_MIN;
	return (int)l;
}

bool RGValue::asBool() const {
	if (_type == RG_BOOL) return _u.b;
	if (_type == RG_NUMBER) return _u.n != 0;
	return false;
}

const char* RGValue::asString() const {
	return _type == RG_STRING ? _u.s : "";
}

RGColor RGValue::asColor() const {
	if (_type != RG_COLOR) return RGColor();
	return RGColor(_u.c[0], _u.c[1], _u.c[2], _u.c[3]);
}

RGVector RGValue::asVector() const {
	if (_type != RG_VECTOR) return RGVector();
	if (_hasZ) return RGVector(_u.v[0], _u.v[1], _u.v[2]);
	return RGVector(_u.v[0], _u.v[1]);
}

double RGMessage::number(uint8_t i, double defaultValue) const {
	if (i < _n && _v[i].type() == RG_NUMBER) return _v[i].asNumber();
	return defaultValue;
}

bool RGMessage::boolean(uint8_t i, bool defaultValue) const {
	if (i < _n && _v[i].type() == RG_BOOL) return _v[i].asBool();
	return defaultValue;
}

const char* RGMessage::string(uint8_t i) const {
	return i < _n ? _v[i].asString() : "";
}

// ---------------------------------------------------------------------------
// Setup and update
// ---------------------------------------------------------------------------

RGArduino::RGArduino()
	: _s(0), _connected(false), _lineReady(false), _overflow(false), _clobbered(false),
	  _depth(0), _nWatch(0), _nHandler(0), _lineLen(0), _lastId(0),
	  _timeout(RGARDUINO_DEFAULT_TIMEOUT), _onConnect(0), _onError(0) {
	for (uint8_t i = 0; i < RGARDUINO_MAX_WATCHES; i++) {
		_watch[i].path = 0;
		_watch[i].fn = 0;
	}
	for (uint8_t i = 0; i < RGARDUINO_MAX_HANDLERS; i++) {
		_handler[i].name = 0;
		_handler[i].fn = 0;
	}
	_err[0] = 0;
	_buf[0] = 0;
}

void RGArduino::begin(Stream& stream) {
	_s = &stream;
	_connected = false;
	_lineReady = false;
	_overflow = false;
	_clobbered = false;
	_depth = 0;
	_lineLen = 0;
	_lastId = 0;
	_err[0] = 0;
	_s->print(F("@HELLO "));
	_s->print((int)RGARDUINO_PROTOCOL_VERSION);
	endLine();
}

void RGArduino::update() {
	if (!_s) return;
	while (pollLine()) {
		handleLine();
	}
}

bool RGArduino::waitForGadget(unsigned long timeoutMs) {
	if (!_s) return false;
	unsigned long start = millis();
	while (!_connected) {
		update();
		if (_connected) break;
		if (timeoutMs != 0 && (unsigned long)(millis() - start) >= timeoutMs) break;
		yield();
	}
	return _connected;
}

// Reads bytes until a complete line is in _buf (NUL terminated). The line stays
// valid until the next call. Returns false when no complete line is available.
bool RGArduino::pollLine() {
	if (_lineReady) {
		_lineReady = false;
		_lineLen = 0;
	}
	while (_s->available() > 0) {
		int c = _s->read();
		if (c < 0) break;
		if (_depth > 0) _clobbered = true;  // a callback is still reading the old line
		if (c == '\r') continue;
		if (c == '\n') {
			if (_overflow) {
				_overflow = false;
				_lineLen = 0;
				fail(F("line too long, dropped"), true);
				continue;
			}
			if (_lineLen == 0) continue;
			_buf[_lineLen] = 0;
			_lineReady = true;
			return true;
		}
		if (_overflow) continue;
		if (_lineLen < RGARDUINO_LINE_SIZE - 1) {
			_buf[_lineLen++] = (char)c;
		} else {
			_overflow = true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------
// Parsing
// ---------------------------------------------------------------------------

// Next token of the line, NUL terminated in place. Quoted strings are
// unescaped in place and returned without the quotes. NULL at the end.
char* RGArduino::nextToken(char*& p, bool& quoted) {
	while (*p == ' ' || *p == '\t') p++;
	if (*p == 0) return 0;
	if (*p == '"') {
		quoted = true;
		char* r = p + 1;
		char* start = r;
		char* w = r;
		while (*r != 0 && *r != '"') {
			char c = *r++;
			if (c == '\\' && *r != 0) {
				c = *r++;
				if (c == 'n') c = '\n';
				else if (c == 'r') c = '\r';
				else if (c == 't') c = '\t';
			}
			*w++ = c;
		}
		bool closed = (*r == '"');
		*w = 0;
		p = closed ? r + 1 : r;
		return start;
	}
	quoted = false;
	char* start = p;
	while (*p != 0 && *p != ' ' && *p != '\t') p++;
	if (*p != 0) {
		*p = 0;
		p++;
	}
	return start;
}

void RGArduino::parseValue(char* t, bool quoted, RGValue& v) {
	v._type = RG_INVALID;
	v._hasZ = false;
	v._u.n = 0;
	if (quoted) {
		v._type = RG_STRING;
		v._u.s = t;
		return;
	}
	if (strcmp(t, "nil") == 0) {
		v._type = RG_NIL;
		return;
	}
	if (strcmp(t, "true") == 0) {
		v._type = RG_BOOL;
		v._u.b = true;
		return;
	}
	if (strcmp(t, "false") == 0) {
		v._type = RG_BOOL;
		v._u.b = false;
		return;
	}
	if (t[0] == '#') {
		size_t len = strlen(t) - 1;
		if (len != 6 && len != 8) return;
		uint8_t bytes[4] = {0, 0, 0, 255};
		for (size_t i = 0; i < len / 2; i++) {
			int hi = hexVal(t[1 + i * 2]);
			int lo = hexVal(t[2 + i * 2]);
			if (hi < 0 || lo < 0) return;
			bytes[i] = (uint8_t)(hi * 16 + lo);
		}
		v._type = RG_COLOR;
		for (uint8_t i = 0; i < 4; i++) v._u.c[i] = bytes[i];
		return;
	}
	if (t[0] == '(') {
		float comp[3];
		uint8_t n = 0;
		char* p = t + 1;
		for (;;) {
			char* e;
			double d = strtod(p, &e);
			if (e == p || n >= 3) return;
			comp[n++] = (float)d;
			p = e;
			if (*p == ',') {
				p++;
			} else if (*p == ')' && p[1] == 0) {
				break;
			} else {
				return;
			}
		}
		if (n < 2) return;
		v._type = RG_VECTOR;
		v._hasZ = (n == 3);
		for (uint8_t i = 0; i < n; i++) v._u.v[i] = comp[i];
		return;
	}
	char first = t[0];
	if ((first >= '0' && first <= '9') || first == '-' || first == '+' || first == '.') {
		char* e;
		double d = strtod(t, &e);
		if (e != t && *e == 0) {
			v._type = RG_NUMBER;
			v._u.n = d;
		}
	}
}

// Splits "@CMD arg1 values..." in place. cmd and arg1 are plain tokens (arg1 is ""
// when missing), the rest is parsed into values (at most maxValues).
bool RGArduino::parseLine(char* line, const char*& cmd, const char*& arg1,
		RGValue* values, uint8_t maxValues, uint8_t& count) {
	count = 0;
	if (line[0] != '@') return false;
	char* p = line + 1;
	bool quoted;
	char* t = nextToken(p, quoted);
	if (!t) return false;
	cmd = t;
	t = nextToken(p, quoted);
	arg1 = t ? t : "";
	while (count < maxValues) {
		t = nextToken(p, quoted);
		if (!t) break;
		parseValue(t, quoted, values[count]);
		count++;
	}
	return true;
}

// Looks, without changing the line, for "@RET <id>" / "@ERR <id>" with id 1..65535.
bool RGArduino::peekReply(const char* line, uint16_t& id, bool& isError) {
	if (line[0] != '@') return false;
	if (strncmp(line + 1, "RET ", 4) == 0) isError = false;
	else if (strncmp(line + 1, "ERR ", 4) == 0) isError = true;
	else return false;
	char* e;
	unsigned long v = strtoul(line + 5, &e, 10);
	if (e == line + 5 || v == 0 || v > 65535UL) return false;
	id = (uint16_t)v;
	return true;
}

// ---------------------------------------------------------------------------
// Handling received lines
// ---------------------------------------------------------------------------

void RGArduino::handleLine() {
	if (_depth > 0) {
		// A callback is running and owns the buffer (see the reentrancy notes).
		fail(F("line dropped during nested request"), false);
		return;
	}
	_clobbered = false;
	RGValue values[RGARDUINO_MAX_ARGS];
	const char* cmd;
	const char* arg1;
	uint8_t n;
	if (!parseLine(_buf, cmd, arg1, values, RGARDUINO_MAX_ARGS, n)) return;

	if (strcmp(cmd, "HELLO") == 0) {
		int version = atoi(arg1);
		if (version != RGARDUINO_PROTOCOL_VERSION) {
			sendVersionError(version);
			return;
		}
		_s->print(F("@READY "));
		_s->print((int)RGARDUINO_PROTOCOL_VERSION);
		endLine();
		handshakeDone();
	} else if (strcmp(cmd, "READY") == 0) {
		int version = atoi(arg1);
		if (version != RGARDUINO_PROTOCOL_VERSION) {
			sendVersionError(version);
			return;
		}
		if (!_connected) handshakeDone();
	} else if (strcmp(cmd, "VAL") == 0) {
		RGValue nilValue;
		const RGValue& value = n > 0 ? values[0] : nilValue;
		for (uint8_t i = 0; i < _nWatch; i++) {
			if (_watch[i].path == 0 || _watch[i].fn == 0) continue;
			if (strcmp(_watch[i].path, arg1) != 0) continue;
			_depth++;
			_watch[i].fn(value);
			_depth--;
			if (_clobbered) break;
		}
	} else if (strcmp(cmd, "MSG") == 0) {
		RGMessage message(arg1, values, n);
		for (uint8_t i = 0; i < _nHandler; i++) {
			if (_handler[i].name == 0 || _handler[i].fn == 0) continue;
			if (strcmp(_handler[i].name, arg1) != 0) continue;
			_depth++;
			_handler[i].fn(message);
			_depth--;
			if (_clobbered) break;
		}
	} else if (strcmp(cmd, "ERR") == 0) {
		if (atoi(arg1) == 0) {
			if (n > 0 && values[0].type() == RG_STRING) fail(values[0].asString(), true);
			else fail(F("error from gadget"), true);
		}
		// An error with an id nobody waits for is a late answer: ignored.
	}
	// RET with nobody waiting (late answer) and unknown commands are ignored.
}

void RGArduino::handshakeDone() {
	_connected = true;
	for (uint8_t i = 0; i < _nWatch; i++) {
		if (_watch[i].path != 0) sendWatch(_watch[i].path, true);
	}
	if (_onConnect) {
		_depth++;
		_onConnect();
		_depth--;
	}
}

void RGArduino::sendVersionError(int version) {
	_s->print(F("@ERR 0 \"protocol version "));
	_s->print(version);
	_s->print(F(" not supported\""));
	endLine();
}

bool RGArduino::waitReply(uint16_t id, RGValue& out) {
	out = RGValue();
	unsigned long start = millis();
	for (;;) {
		while (pollLine()) {
			uint16_t replyId;
			bool isError;
			if (peekReply(_buf, replyId, isError)) {
				if (replyId != id) continue;  // answer to an old request: ignore
				const char* cmd;
				const char* arg1;
				uint8_t n;
				RGValue first[1];
				parseLine(_buf, cmd, arg1, first, 1, n);
				if (isError) {
					if (n > 0 && first[0].type() == RG_STRING) fail(first[0].asString(), true);
					else fail(F("error from gadget"), true);
					return false;
				}
				if (n > 0) out = first[0];
				return true;
			}
			handleLine();  // watches, messages, handshake (dropped inside a callback)
		}
		if ((unsigned long)(millis() - start) >= _timeout) {
			fail(F("timeout"), true);
			return false;
		}
		yield();
	}
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

void RGArduino::fail(const char* message, bool notify) {
	size_t i = 0;
	if (message) {
		while (message[i] != 0 && i < RGARDUINO_ERROR_SIZE - 1) {
			_err[i] = message[i];
			i++;
		}
	}
	_err[i] = 0;
	if (notify) notifyError();
}

void RGArduino::fail(const __FlashStringHelper* message, bool notify) {
	size_t i = 0;
	while (i < RGARDUINO_ERROR_SIZE - 1) {
		char c = readFlashChar(message, i);
		if (c == 0) break;
		_err[i] = c;
		i++;
	}
	_err[i] = 0;
	if (notify) notifyError();
}

void RGArduino::notifyError() {
	if (_onError) {
		_depth++;
		_onError(_err);
		_depth--;
	}
}

bool RGArduino::checkType(const RGValue& v, RGType expected) {
	if (v.type() == expected) return true;
	fail(F("unexpected value type"), false);
	return false;
}

bool RGArduino::copyString(const RGValue& v, char* buf, size_t size) {
	if (!checkType(v, RG_STRING)) {
		clearBuffer(buf, size);
		return false;
	}
	if (buf == 0 || size == 0) return false;
	const char* s = v.asString();
	size_t i = 0;
	while (s[i] != 0 && i < size - 1) {
		buf[i] = s[i];
		i++;
	}
	buf[i] = 0;
	if (s[i] != 0) fail(F("string truncated"), false);
	return true;
}

void RGArduino::clearBuffer(char* buf, size_t size) {
	if (buf != 0 && size > 0) buf[0] = 0;
}

bool RGArduino::started() {
	if (_s) return true;
	fail(F("begin() not called"), false);
	return false;
}

// ---------------------------------------------------------------------------
// Watches and message handlers
// ---------------------------------------------------------------------------

bool RGArduino::watch(const char* path, RGWatchHandler fn) {
	if (path == 0) return false;
	int slot = -1;
	int freeSlot = -1;
	for (uint8_t i = 0; i < _nWatch; i++) {
		if (_watch[i].path == 0) {
			if (freeSlot < 0) freeSlot = i;
		} else if (strcmp(_watch[i].path, path) == 0) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		if (freeSlot >= 0) {
			slot = freeSlot;
		} else if (_nWatch < RGARDUINO_MAX_WATCHES) {
			slot = _nWatch++;
		} else {
			fail(F("too many watches"), false);
			return false;
		}
		_watch[slot].path = path;
	}
	_watch[slot].fn = fn;
	if (_connected && _s) sendWatch(path, true);
	return true;
}

void RGArduino::unwatch(const char* path) {
	if (path == 0) return;
	for (uint8_t i = 0; i < _nWatch; i++) {
		if (_watch[i].path != 0 && strcmp(_watch[i].path, path) == 0) {
			_watch[i].path = 0;
			_watch[i].fn = 0;
			if (_connected && _s) sendWatch(path, false);
			return;
		}
	}
}

bool RGArduino::on(const char* name, RGMessageHandler fn) {
	if (name == 0) return false;
	int slot = -1;
	int freeSlot = -1;
	for (uint8_t i = 0; i < _nHandler; i++) {
		if (_handler[i].name == 0) {
			if (freeSlot < 0) freeSlot = i;
		} else if (strcmp(_handler[i].name, name) == 0) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		if (freeSlot >= 0) {
			slot = freeSlot;
		} else if (_nHandler < RGARDUINO_MAX_HANDLERS) {
			slot = _nHandler++;
		} else {
			fail(F("too many handlers"), false);
			return false;
		}
		_handler[slot].name = name;
	}
	_handler[slot].fn = fn;
	return true;
}

void RGArduino::off(const char* name) {
	if (name == 0) return;
	for (uint8_t i = 0; i < _nHandler; i++) {
		if (_handler[i].name != 0 && strcmp(_handler[i].name, name) == 0) {
			_handler[i].name = 0;
			_handler[i].fn = 0;
			return;
		}
	}
}

// ---------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------

uint16_t RGArduino::nextId() {
	_lastId = (_lastId >= 65535U) ? 1 : (uint16_t)(_lastId + 1);
	_err[0] = 0;  // a new request starts with no error
	return _lastId;
}

// Writes "@CMD " (and "<id> " for requests); the caller writes the rest.
void RGArduino::sendHead(uint8_t cmd, uint16_t id) {
	switch (cmd) {
		case CMD_SET:
			_s->print(F("@SET "));
			break;
		case CMD_GET:
			_s->print(F("@GET "));
			_s->print((unsigned int)id);
			writeSpace();
			break;
		case CMD_CALL:
			_s->print(F("@CALL "));
			_s->print((unsigned int)id);
			writeSpace();
			break;
		default:
			_s->print(F("@MSG "));
			break;
	}
}

void RGArduino::sendWatch(const char* path, bool watching) {
	_s->print(watching ? F("@WATCH ") : F("@UNWATCH "));
	_s->print(path);
	endLine();
}

void RGArduino::writeSpace() {
	_s->write((uint8_t)' ');
}

void RGArduino::endLine() {
	_s->write((uint8_t)'\n');
}

void RGArduino::writeHex(uint8_t b) {
	static const char digits[] = "0123456789ABCDEF";
	_s->write((uint8_t)digits[b >> 4]);
	_s->write((uint8_t)digits[b & 15]);
}

void RGArduino::writeEscaped(char c) {
	switch (c) {
		case '"':
			_s->print(F("\\\""));
			break;
		case '\\':
			_s->print(F("\\\\"));
			break;
		case '\n':
			_s->print(F("\\n"));
			break;
		case '\r':
			_s->print(F("\\r"));
			break;
		case '\t':
			_s->print(F("\\t"));
			break;
		default:
			_s->write((uint8_t)c);
			break;
	}
}

// Whole numbers are written without decimals. NaN and infinity become nil.
// (Print::print on AVR cannot write numbers beyond about 4.29e9 with decimals.)
void RGArduino::writeNumber(double v) {
	if ((v - v) != 0) {
		_s->print(F("nil"));
		return;
	}
	if (v > -2000000000.0 && v < 2000000000.0) {
		long l = (long)v;
		if ((double)l == v) {
			_s->print(l);
			return;
		}
	}
	_s->print(v, 6);
}

void RGArduino::writeValue(int v) {
	if (_s) _s->print(v);
}

void RGArduino::writeValue(unsigned int v) {
	if (_s) _s->print(v);
}

void RGArduino::writeValue(long v) {
	if (_s) _s->print(v);
}

void RGArduino::writeValue(unsigned long v) {
	if (_s) _s->print(v);
}

void RGArduino::writeValue(float v) {
	if (_s) writeNumber((double)v);
}

void RGArduino::writeValue(double v) {
	if (_s) writeNumber(v);
}

void RGArduino::writeValue(bool v) {
	if (!_s) return;
	if (v) _s->print(F("true"));
	else _s->print(F("false"));
}

void RGArduino::writeValue(const char* s) {
	if (!_s) return;
	if (s == 0) {
		_s->print(F("nil"));
		return;
	}
	_s->write((uint8_t)'"');
	while (*s != 0) writeEscaped(*s++);
	_s->write((uint8_t)'"');
}

void RGArduino::writeValue(const __FlashStringHelper* s) {
	if (!_s) return;
	if (s == 0) {
		_s->print(F("nil"));
		return;
	}
	_s->write((uint8_t)'"');
	for (size_t i = 0;; i++) {
		char c = readFlashChar(s, i);
		if (c == 0) break;
		writeEscaped(c);
	}
	_s->write((uint8_t)'"');
}

void RGArduino::writeValue(const String& s) {
	writeValue(s.c_str());
}

void RGArduino::writeValue(const RGColor& c) {
	if (!_s) return;
	_s->write((uint8_t)'#');
	writeHex(c.r);
	writeHex(c.g);
	writeHex(c.b);
	if (c.a != 255) writeHex(c.a);
}

void RGArduino::writeValue(const RGVector& v) {
	if (!_s) return;
	_s->write((uint8_t)'(');
	writeNumber(v.x);
	_s->write((uint8_t)',');
	writeNumber(v.y);
	if (v.hasZ) {
		_s->write((uint8_t)',');
		writeNumber(v.z);
	}
	_s->write((uint8_t)')');
}

void RGArduino::writeValue(const RGValue& v) {
	switch (v.type()) {
		case RG_NUMBER:
			writeValue(v.asNumber());
			break;
		case RG_BOOL:
			writeValue(v.asBool());
			break;
		case RG_STRING:
			writeValue(v.asString());
			break;
		case RG_COLOR:
			writeValue(v.asColor());
			break;
		case RG_VECTOR:
			writeValue(v.asVector());
			break;
		default:
			writeValue(RGNil());
			break;
	}
}

void RGArduino::writeValue(const RGNil&) {
	if (_s) _s->print(F("nil"));
}

void RGArduino::writeValue(decltype(nullptr)) {
	if (_s) _s->print(F("nil"));
}

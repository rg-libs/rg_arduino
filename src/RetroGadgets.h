/*
  rg_arduino - control a Retro Gadgets gadget from a sketch over the serial port.

  Sketch side of the library. The protocol is described in extras/protocol.md.

  Quick start:

    #include <RetroGadgets.h>
    RGArduino gadget;

    void setup() {
      Serial.begin(115200);
      gadget.begin(Serial);
    }

    void loop() {
      gadget.update();                          // call it often, never blocks
      gadget.set("Led0.State", true);           // @SET
      float v = gadget.getNumber("Knob0.Value"); // @GET, waits for the answer
      gadget.call("VideoChip0:Clear", RGColor(0, 0, 64));
    }

  Configuration macros (define them before the include, or with -D):

    RGARDUINO_LINE_SIZE       longest line received, in bytes (96 on AVR, 256 elsewhere)
    RGARDUINO_MAX_WATCHES     number of watch() paths (8)
    RGARDUINO_MAX_HANDLERS    number of on() message handlers (8)
    RGARDUINO_MAX_ARGS        values read from one line (8); extra values are ignored
    RGARDUINO_ERROR_SIZE      size of the lastError() text (40 on AVR, 64 elsewhere)
    RGARDUINO_DEFAULT_TIMEOUT default timeout of get/call requests, in ms (500)

  Memory: one line buffer (RGARDUINO_LINE_SIZE) plus the small tables above, all
  static inside the RGArduino object. No heap is used by the library.

  Reentrancy (callbacks): a callback of watch(), on(), onConnect() or onError()
  may call set(), call(), send() and also the blocking get*() / call*()
  requests. There is only one line buffer, so a blocking request made inside a
  callback reuses it, and then:
    * the values of the line being handled (in particular strings returned by
      asString() / RGMessage::string()) are no longer valid after the request:
      read what you need first, or copy the strings;
    * the remaining handlers of that same line are not called;
    * lines that are not the answer, arriving while the nested request waits,
      are dropped (lastError() says "line dropped during nested request");
    * calling update() or waitForGadget() inside a callback drops the lines too.
  Outside callbacks nothing is lost: while a request waits for its answer,
  other lines (watches, messages) are handled normally.
*/

#ifndef RETROGADGETS_H
#define RETROGADGETS_H

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

#define RGARDUINO_VERSION_STRING "1.0.0"
#define RGARDUINO_PROTOCOL_VERSION 1

#ifndef RGARDUINO_LINE_SIZE
	#if defined(__AVR__)
		#define RGARDUINO_LINE_SIZE 96
	#else
		#define RGARDUINO_LINE_SIZE 256
	#endif
#endif

#ifndef RGARDUINO_MAX_WATCHES
	#define RGARDUINO_MAX_WATCHES 8
#endif

#ifndef RGARDUINO_MAX_HANDLERS
	#define RGARDUINO_MAX_HANDLERS 8
#endif

#ifndef RGARDUINO_MAX_ARGS
	#define RGARDUINO_MAX_ARGS 8
#endif

#ifndef RGARDUINO_ERROR_SIZE
	#if defined(__AVR__)
		#define RGARDUINO_ERROR_SIZE 40
	#else
		#define RGARDUINO_ERROR_SIZE 64
	#endif
#endif

#ifndef RGARDUINO_DEFAULT_TIMEOUT
	#define RGARDUINO_DEFAULT_TIMEOUT 500
#endif

// A colour: sent as #RRGGBB, or #RRGGBBAA when a is not 255.
struct RGColor {
	uint8_t r, g, b, a;
	RGColor() : r(0), g(0), b(0), a(255) {}
	RGColor(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255)
		: r(red), g(green), b(blue), a(alpha) {}
};

// A vector: sent as (x,y) or (x,y,z).
struct RGVector {
	float x, y, z;
	bool hasZ;
	RGVector() : x(0), y(0), z(0), hasZ(false) {}
	RGVector(float vx, float vy) : x(vx), y(vy), z(0), hasZ(false) {}
	RGVector(float vx, float vy, float vz) : x(vx), y(vy), z(vz), hasZ(true) {}
};

// The nil value (nil in Lua). nullptr works too.
struct RGNil {};

enum RGType {
	RG_NIL = 0,
	RG_NUMBER,
	RG_BOOL,
	RG_STRING,
	RG_COLOR,
	RG_VECTOR,
	RG_INVALID  // a token that is not a valid value
};

class RGArduino;

// A value received from the gadget. Strings point into the receive buffer.
class RGValue {
public:
	RGValue() : _type(RG_NIL), _hasZ(false) { _u.n = 0; }

	RGType type() const { return (RGType)_type; }
	bool isNil() const { return _type == RG_NIL; }
	bool isNumber() const { return _type == RG_NUMBER; }
	bool isBool() const { return _type == RG_BOOL; }
	bool isString() const { return _type == RG_STRING; }

	double asNumber() const;          // numbers; true = 1, false = 0; else 0
	long asLong() const;              // asNumber() rounded, limited to the long range
	int asInt() const;                // asNumber() rounded, limited to the int range
	bool asBool() const;              // booleans; numbers are true when not 0; else false
	const char* asString() const;     // strings; else "". Valid only until the next update()/get/call
	RGColor asColor() const;          // colours; else black
	RGVector asVector() const;        // vectors; else (0,0)

private:
	friend class RGArduino;
	uint8_t _type;
	bool _hasZ;
	union {
		double n;
		bool b;
		const char* s;
		uint8_t c[4];
		float v[3];
	} _u;
};

// A message from the gadget (arduino.Send(name, ...)), given to on() handlers.
class RGMessage {
public:
	const char* name() const { return _name; }
	uint8_t count() const { return _n; }
	RGValue value(uint8_t i) const { return i < _n ? _v[i] : RGValue(); }
	double number(uint8_t i, double defaultValue = 0) const;
	bool boolean(uint8_t i, bool defaultValue = false) const;
	const char* string(uint8_t i) const;  // "" when missing or not a string

private:
	friend class RGArduino;
	RGMessage(const char* name, const RGValue* values, uint8_t n) : _name(name), _v(values), _n(n) {}
	const char* _name;
	const RGValue* _v;
	uint8_t _n;
};

typedef void (*RGWatchHandler)(const RGValue& value);
typedef void (*RGMessageHandler)(RGMessage& message);
typedef void (*RGConnectHandler)();
typedef void (*RGErrorHandler)(const char* message);

class RGArduino {
public:
	RGArduino();

	// --- Connection ---------------------------------------------------------

	// Starts on a stream (Serial, Serial1, SoftwareSerial, USB serial...). Call
	// Serial.begin(115200) first. Sends @HELLO 1. Watches and handlers
	// registered before begin() are kept.
	void begin(Stream& stream);

	// Reads the available bytes and handles the complete lines. Never blocks.
	void update();

	// True after the handshake with the gadget.
	bool connected() const { return _connected; }

	// Calls update() until connected or timeoutMs has passed (0 = no limit).
	bool waitForGadget(unsigned long timeoutMs = 0);

	// Called after every handshake (also when the gadget restarts).
	void onConnect(RGConnectHandler fn) { _onConnect = fn; }

	// Called for errors from the gadget (@ERR) and for local errors (timeout,
	// line too long). message is also kept in lastError().
	void onError(RGErrorHandler fn) { _onError = fn; }

	// Timeout of the blocking requests, in ms (default RGARDUINO_DEFAULT_TIMEOUT).
	void setTimeout(unsigned long ms) { _timeout = ms; }
	unsigned long timeout() const { return _timeout; }

	// Last error text. Empty ("") when the last request succeeded. The text
	// lives in the object, valid until the next error.
	const char* lastError() const { return _err; }
	void clearError() { _err[0] = 0; }

	// --- Sketch -> gadget: commands without answer ---------------------------

	// @SET path value. path: "Led0.State", "LedStrip0.States[3]", "game.score".
	// value: int, long, unsigned, float, double, bool, string, String,
	// F("..."), RGColor, RGVector, nullptr / RGNil. Not for 64-bit integers
	// (cast them to long or double). Paths can be char arrays, String or F("...").
	template<typename P, typename T>
	bool set(const P& path, const T& value) {
		if (!started()) return false;
		sendHead(CMD_SET, 0);
		_s->print(path);
		writeSpace();
		writeValue(value);
		endLine();
		return true;
	}

	// @CALL 0 path args...: calls a method ("VideoChip0:Clear") or an exposed
	// function ("game:AddScore"); the return value is not sent back.
	template<typename P, typename... A>
	bool call(const P& path, const A&... args) {
		if (!started()) return false;
		sendHead(CMD_CALL, 0);
		_s->print(path);
		writeArgs(args...);
		endLine();
		return true;
	}

	// @MSG name args...: message for the gadget code (arduino.On(name, fn)).
	template<typename P, typename... A>
	bool send(const P& name, const A&... args) {
		if (!started()) return false;
		sendHead(CMD_MSG, 0);
		_s->print(name);
		writeArgs(args...);
		endLine();
		return true;
	}

	// --- Sketch -> gadget: requests that wait for the answer ------------------
	//
	// They send @GET / @CALL with a request id and wait up to timeout() ms for
	// the @RET / @ERR with the same id. Meanwhile the other lines are handled
	// as usual. On error or timeout they return the default (or false),
	// lastError() tells why, and the onError handler is called. A wrong type of
	// answer (a string for getNumber...) returns the default and sets lastError()
	// without calling onError.

	// Value of a property or exposed field.
	template<typename P>
	double getNumber(const P& path, double defaultValue = 0) {
		RGValue v;
		if (!requestGet(path, v)) return defaultValue;
		if (!checkType(v, RG_NUMBER)) return defaultValue;
		return v._u.n;
	}

	template<typename P>
	long getInt(const P& path, long defaultValue = 0) {
		RGValue v;
		if (!requestGet(path, v)) return defaultValue;
		if (!checkType(v, RG_NUMBER)) return defaultValue;
		return v.asLong();
	}

	template<typename P>
	bool getBool(const P& path, bool defaultValue = false) {
		RGValue v;
		if (!requestGet(path, v)) return defaultValue;
		if (!checkType(v, RG_BOOL)) return defaultValue;
		return v._u.b;
	}

	// Copies a string value into buf (cut to size - 1 chars, always terminated).
	// Returns false on failure; buf is then "".
	template<typename P>
	bool getString(const P& path, char* buf, size_t size) {
		RGValue v;
		if (!requestGet(path, v)) { clearBuffer(buf, size); return false; }
		return copyString(v, buf, size);
	}

	// @CALL id path args...: calls and returns the first returned value
	// (0 / false on failure). To know if it failed, check lastError()[0].
	template<typename P, typename... A>
	double callNumber(const P& path, const A&... args) {
		RGValue v;
		if (!requestCall(v, path, args...)) return 0;
		if (!checkType(v, RG_NUMBER)) return 0;
		return v._u.n;
	}

	template<typename P, typename... A>
	bool callBool(const P& path, const A&... args) {
		RGValue v;
		if (!requestCall(v, path, args...)) return false;
		if (!checkType(v, RG_BOOL)) return false;
		return v._u.b;
	}

	// Note the order: buffer first, then the path and the arguments.
	template<typename P, typename... A>
	bool callString(char* buf, size_t size, const P& path, const A&... args) {
		RGValue v;
		if (!requestCall(v, path, args...)) { clearBuffer(buf, size); return false; }
		return copyString(v, buf, size);
	}

	// Calls and waits for the answer, ignoring the returned values. True if
	// the gadget answered without error.
	template<typename P, typename... A>
	bool callWait(const P& path, const A&... args) {
		RGValue v;
		return requestCall(v, path, args...);
	}

	// --- Gadget -> sketch ------------------------------------------------------

	// @WATCH: fn is called with the value now and every time it changes. The
	// path pointer is stored, not copied (to save RAM): pass a string literal
	// or a string that lives forever. Watching again the same path replaces
	// the handler. Handlers are kept across reconnections. False when the
	// table is full (RGARDUINO_MAX_WATCHES).
	bool watch(const char* path, RGWatchHandler fn);

	// @UNWATCH. Safe also inside a handler.
	void unwatch(const char* path);

	// Handler for @MSG name. Same storage rule as watch(): name must live
	// forever. A message with no handler is ignored here.
	bool on(const char* name, RGMessageHandler fn);
	void off(const char* name);

	// --- Writing values (used by the templates above) ----------------------------

	void writeValue(int v);
	void writeValue(unsigned int v);
	void writeValue(long v);
	void writeValue(unsigned long v);
	void writeValue(float v);
	void writeValue(double v);        // NaN and infinity are sent as nil
	void writeValue(bool v);
	void writeValue(const char* s);   // quoted and escaped; NULL is nil
	void writeValue(const __FlashStringHelper* s);
	void writeValue(const String& s);
	void writeValue(const RGColor& c);
	void writeValue(const RGVector& v);
	void writeValue(const RGValue& v);
	void writeValue(const RGNil& v);
	void writeValue(decltype(nullptr));

private:
	RGArduino(const RGArduino&) = delete;
	RGArduino& operator=(const RGArduino&) = delete;

	enum { CMD_SET = 0, CMD_GET, CMD_CALL, CMD_MSG };

	struct WatchEntry {
		const char* path;
		RGWatchHandler fn;
	};
	struct HandlerEntry {
		const char* name;
		RGMessageHandler fn;
	};

	// Argument lists: each value is preceded by a space.
	void writeArgs() {}
	template<typename T, typename... R>
	void writeArgs(const T& first, const R&... rest) {
		writeSpace();
		writeValue(first);
		writeArgs(rest...);
	}

	template<typename P>
	bool requestGet(const P& path, RGValue& out) {
		if (!started()) return false;
		uint16_t id = nextId();
		sendHead(CMD_GET, id);
		_s->print(path);
		endLine();
		return waitReply(id, out);
	}

	template<typename P, typename... A>
	bool requestCall(RGValue& out, const P& path, const A&... args) {
		if (!started()) return false;
		uint16_t id = nextId();
		sendHead(CMD_CALL, id);
		_s->print(path);
		writeArgs(args...);
		endLine();
		return waitReply(id, out);
	}

	bool started();
	uint16_t nextId();
	void sendHead(uint8_t cmd, uint16_t id);
	void sendWatch(const char* path, bool watching);
	void writeSpace();
	void endLine();
	void writeNumber(double v);
	void writeEscaped(char c);
	void writeHex(uint8_t b);

	bool pollLine();
	void handleLine();
	bool waitReply(uint16_t id, RGValue& out);
	void handshakeDone();
	void sendVersionError(int version);

	void fail(const char* message, bool notify);
	void fail(const __FlashStringHelper* message, bool notify);
	void notifyError();
	bool checkType(const RGValue& v, RGType expected);
	bool copyString(const RGValue& v, char* buf, size_t size);
	static void clearBuffer(char* buf, size_t size);

	static char* nextToken(char*& p, bool& quoted);
	static void parseValue(char* token, bool quoted, RGValue& out);
	static bool parseLine(char* line, const char*& cmd, const char*& arg1,
		RGValue* values, uint8_t maxValues, uint8_t& count);
	static bool peekReply(const char* line, uint16_t& id, bool& isError);

	Stream* _s;
	bool _connected;
	bool _lineReady;
	bool _overflow;
	bool _clobbered;
	uint8_t _depth;       // > 0 while a user callback runs
	uint8_t _nWatch;      // highest used slot + 1
	uint8_t _nHandler;
	uint16_t _lineLen;
	uint16_t _lastId;
	unsigned long _timeout;
	RGConnectHandler _onConnect;
	RGErrorHandler _onError;
	WatchEntry _watch[RGARDUINO_MAX_WATCHES];
	HandlerEntry _handler[RGARDUINO_MAX_HANDLERS];
	char _err[RGARDUINO_ERROR_SIZE];
	char _buf[RGARDUINO_LINE_SIZE];
};

#endif

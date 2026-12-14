--- rg_arduino | V.1.0 ---
-- Talk to an Arduino (or any board) from the gadget over a Serial module.
--
-- The sketch can read and write the gadget's modules, call their methods,
-- watch values and exchange named messages. The protocol is plain text, one
-- line per command (extras/protocol.md).
--
-- Setup:
--   local arduino = require("rg_arduino")
--   arduino.Begin(gdt.Serial0)
--   arduino.Scan()  -- optional: looks for the port of the board
--   function eventChannel1(sender, event) arduino.Event(event) end
--   function update() arduino.Update() end
--
-- Files:
--   init.lua      public API, state, command dispatch
--   protocol.lua  line tokenizer, value parser and formatter, paths
--
-- Notes:
--   Lines queued during a tick are sent together at the end of arduino.Update,
--   with a single Serial write. There is no limit on the queue: a watch on
--   something that changes every tick sends one line per tick.

local protocol = require("./protocol")

local lib = {}

-- When true, every line sent and received is printed
lib.debugMode = false

local VERSION = 1
-- Seconds between two @HELLO while the sketch doesn't answer
local HELLO_INTERVAL = 1
-- Port scan: seconds to wait for a port to open before trying the next one
local OPEN_TIMEOUT = 1

-- What the library remembers between ticks
local state = {
	serial = nil,
	echo = true,
	-- Set of module names the sketch may reach, nil for all
	exposeSet = nil,
	connected = false,
	handshaking = false,
	nextHello = 0,
	-- Lines waiting to be written
	queue = {},
	-- Watches by path, and their order
	watches = {},
	watchOrder = {},
	-- Handlers of @MSG, by message name
	handlers = {},
	-- Tables given to arduino.Expose, by name
	exposed = {},
	onConnect = nil,
	onDisconnect = nil,
	-- Port scan: seconds to wait for the board on each port, and the running scan
	scanTimeout = 3,
	scan = nil,
}

-- HELPERS

local function log(direction: string, line: string)
	if lib.debugMode then
		print("rg_arduino " .. direction .. " " .. line)
	end
end

-- A library message printed only in debug mode
local function debugLog(message: string)
	if lib.debugMode then
		print("rg_arduino: " .. message)
	end
end

-- Seconds since power-on of the CPU running this code
local function now(): number
	local ok, time = pcall(function()
		if CPU and CPU.GetSelf then
			return CPU.GetSelf().Time
		end
		return gdt.CPU0.Time
	end)
	if ok and type(time) == "number" then
		return time
	end
	return 0
end

-- Error text without the "file:line:" prefix of Lua errors
local function cleanError(err: any): string
	if type(err) == "table" and err.message then
		return tostring(err.message)
	end
	local message = tostring(err)
	message = string.gsub(message, "^[^\n]-:%d+:%s", "")
	return message
end

local fail = protocol.Fail

local function queueLine(line: string)
	table.insert(state.queue, line)
end

local function queueError(id: number, message: string)
	queueLine("@ERR " .. protocol.Format(id) .. " " .. protocol.Format(message))
end

-- Writes everything queued with one Serial call
local function flush()
	local queue = state.queue
	if #queue == 0 then
		return
	end
	state.queue = {}
	local serial = state.serial
	if serial == nil then
		return
	end
	for _, line in ipairs(queue) do
		log(">", line)
	end
	local text = table.concat(queue, "\n") .. "\n"
	local ok, err = pcall(function()
		serial:Print(text)
	end)
	if not ok then
		print("rg_arduino: can't write to the serial port: " .. cleanError(err))
	end
end

-- Calls a user callback without letting its errors stop the library
local function callback(fn: any, ...: any)
	if fn == nil then
		return
	end
	local ok, err = pcall(fn, ...)
	if not ok then
		print("rg_arduino: " .. cleanError(err))
	end
end

-- MODULES AND PATHS

-- The table or module a path starts from, and whether it is an exposed table
local function resolveTarget(name: string): (any, boolean)
	local exposed = state.exposed[name]
	if exposed ~= nil then
		return exposed, true
	end
	local ok, module = pcall(function()
		return gdt[name]
	end)
	if not ok or module == nil then
		fail("no module " .. name)
	end
	if state.exposeSet and not state.exposeSet[name] then
		fail("module " .. name .. " is not exposed")
	end
	return module, false
end

local function pathText(path: { [string]: any }): string
	return path.module .. "." .. path.member
end

local function readPath(path: { [string]: any }): any
	if path.kind == "method" then
		fail("can't read " .. path.module .. ":" .. path.member .. ", it is a method")
	end
	local target = resolveTarget(path.module)
	local value = target[path.member]
	if path.index then
		if value == nil then
			fail(pathText(path) .. " is nil")
		end
		value = value[path.index]
	end
	return value
end

local function writePath(path: { [string]: any }, value: any)
	if path.kind == "method" then
		fail("can't set " .. path.module .. ":" .. path.member .. ", it is a method")
	end
	local target = resolveTarget(path.module)
	if path.index then
		local container = target[path.member]
		if container == nil then
			fail(pathText(path) .. " is nil")
		end
		container[path.index] = value
	else
		target[path.member] = value
	end
end

-- Calls a method path with the given packed arguments, returns the packed results
local function callPath(path: { [string]: any }, args: { [any]: any }): { [any]: any }
	if path.kind ~= "method" then
		fail(pathText(path) .. " is not a method, write " .. path.module .. ":" .. path.member)
	end
	local target, isExposed = resolveTarget(path.module)
	local ok, fn = pcall(function()
		return target[path.member]
	end)
	if not ok or type(fn) ~= "function" then
		fail(path.module .. " has no method " .. path.member)
	end
	if isExposed then
		return table.pack(fn(table.unpack(args, 1, args.n)))
	end
	return table.pack(fn(target, table.unpack(args, 1, args.n)))
end

-- Value into its protocol word, or an error "can't send a <type>"
local function encode(value: any): string
	local text, typeName = protocol.Format(value)
	if text == nil then
		fail("can't send a " .. tostring(typeName))
	end
	return text
end

-- WATCHES

local function clearWatches()
	state.watches = {}
	state.watchOrder = {}
end

local function removeWatch(path: string)
	state.watches[path] = nil
	for i, name in ipairs(state.watchOrder) do
		if name == path then
			table.remove(state.watchOrder, i)
			break
		end
	end
end

-- Sends the value of a watch when it changed since the last time
local function pollWatch(watch: { [string]: any })
	local ok, text = pcall(function()
		return encode(readPath(watch.parsed))
	end)
	if not ok then
		removeWatch(watch.path)
		queueError(0, cleanError(text))
		return
	end
	if text ~= watch.last then
		watch.last = text
		queueLine("@VAL " .. watch.path .. " " .. text)
	end
end

local function pollWatches()
	-- A copy, because a failing watch removes itself
	local order = {}
	for i, path in ipairs(state.watchOrder) do
		order[i] = path
	end
	for _, path in ipairs(order) do
		local watch = state.watches[path]
		if watch then
			pollWatch(watch)
		end
	end
end

-- CONNECTION

local function setConnected(newHandshake: boolean)
	local was = state.connected
	state.connected = true
	state.handshaking = false
	if newHandshake or not was then
		callback(state.onConnect)
	end
end

local function setDisconnected()
	state.handshaking = false
	state.queue = {}
	clearWatches()
	if state.connected then
		state.connected = false
		callback(state.onDisconnect)
	end
end

local function startHandshake()
	if state.connected then
		setDisconnected()
	end
	state.handshaking = true
	state.nextHello = now() + HELLO_INTERVAL
	queueLine("@HELLO " .. VERSION)
end

-- True when the version word is ours, otherwise queues the error
local function checkVersion(token: string?): boolean
	if token ~= nil and tonumber(token) == VERSION then
		return true
	end
	queueError(0, "protocol version " .. tostring(token or "?") .. " not supported")
	return false
end

-- PORT SCAN
--
-- One round over the ports: on each one the handshake runs as usual, the scan
-- only moves Port when the port doesn't open or the sketch doesn't answer.

local function finishScan(found: boolean)
	local scan = state.scan
	state.scan = nil
	if found then
		debugLog("board found on port " .. tostring(state.serial.Port))
		return
	end
	pcall(function()
		if state.serial.Port ~= scan.startPort then
			state.serial.Port = scan.startPort
		end
	end)
	debugLog("no board found")
end

-- Moves the scan to its next port, false when there are no more
local function scanNext(): boolean
	local scan = state.scan
	scan.index += 1
	local port = scan.ports[scan.index]
	if port == nil then
		return false
	end
	scan.openDeadline = now() + OPEN_TIMEOUT
	scan.activeSince = nil
	debugLog("trying port " .. tostring(port))
	local ok, err = pcall(function()
		if state.serial.Port ~= port then
			state.serial.Port = port
		end
	end)
	if not ok then
		print("rg_arduino: can't set the port (" .. cleanError(err) .. ")")
		return false
	end
	return true
end

local function updateScan()
	local scan = state.scan
	if state.connected then
		finishScan(true)
		return
	end
	local time = now()
	local moveOn = false
	if state.serial.IsActive then
		if scan.activeSince == nil then
			scan.activeSince = time
		elseif time >= scan.activeSince + state.scanTimeout then
			-- Open, but the sketch doesn't answer
			moveOn = true
		end
	elseif scan.activeSince ~= nil or time >= scan.openDeadline then
		-- Closed again, or never opened (busy or gone)
		moveOn = true
	end
	if moveOn and not scanNext() then
		finishScan(false)
	end
end

-- COMMANDS
--
-- Each takes the words of the line and the request id (0 when it has none).
-- An error raised here becomes @ERR id "message".

local commands = {}

function commands.HELLO(tokens: { string }, id: number)
	if not checkVersion(tokens[2]) then
		return
	end
	-- A sketch that says HELLO has just started: forget what it asked before
	clearWatches()
	queueLine("@READY " .. VERSION)
	setConnected(true)
end

function commands.READY(tokens: { string }, id: number)
	if not checkVersion(tokens[2]) then
		return
	end
	-- Already connected: nothing restarted, keep the watches
	if not state.connected then
		clearWatches()
		setConnected(false)
	end
end

function commands.SET(tokens: { string }, id: number)
	if tokens[2] == nil or tokens[3] == nil then
		fail("usage: @SET path value")
	end
	local path = protocol.ParsePath(tokens[2])
	if path == nil then
		fail("bad path " .. tokens[2])
	end
	writePath(path, protocol.ParseValue(tokens[3]))
end

function commands.GET(tokens: { string }, id: number)
	if tokens[3] == nil then
		fail("usage: @GET id path")
	end
	local path, message = protocol.ParsePath(tokens[3])
	if path == nil then
		fail(message)
	end
	local text = encode(readPath(path))
	queueLine("@RET " .. id .. " " .. text)
end

function commands.CALL(tokens: { string }, id: number)
	if tokens[3] == nil then
		fail("usage: @CALL id path [values]")
	end
	local path, message = protocol.ParsePath(tokens[3])
	if path == nil then
		fail(message)
	end
	local args = protocol.ParseValues(tokens, 4)
	local results = callPath(path, args)
	if id == 0 then
		return
	end
	local words = { "@RET " .. id }
	for i = 1, results.n do
		table.insert(words, encode(results[i]))
	end
	queueLine(table.concat(words, " "))
end

function commands.WATCH(tokens: { string }, id: number)
	if tokens[2] == nil then
		fail("usage: @WATCH path")
	end
	local path, message = protocol.ParsePath(tokens[2])
	if path == nil then
		fail(message)
	end
	if path.kind == "method" then
		fail("can't watch " .. tokens[2] .. ", it is a method")
	end
	-- Watching twice is the same as once
	if state.watches[tokens[2]] then
		return
	end
	local watch = { path = tokens[2], parsed = path, last = nil }
	state.watches[tokens[2]] = watch
	table.insert(state.watchOrder, tokens[2])
	-- First value now, it goes out with this tick's flush
	pollWatch(watch)
end

function commands.UNWATCH(tokens: { string }, id: number)
	if tokens[2] == nil then
		fail("usage: @UNWATCH path")
	end
	removeWatch(tokens[2])
end

function commands.MSG(tokens: { string }, id: number)
	local name = tokens[2]
	if name == nil then
		fail("usage: @MSG name [values]")
	end
	local handler = state.handlers[name]
	if handler == nil then
		fail("no handler for message " .. name)
	end
	local args = protocol.ParseValues(tokens, 3)
	handler(table.unpack(args, 1, args.n))
end

-- The id of a @GET / @CALL: a whole number, 0 or more
local function parseId(token: string?): number?
	local n = token and tonumber(token)
	if n and n == math.floor(n) and n >= 0 then
		return n
	end
	return nil
end

-- Runs one protocol line (starting with @)
local function execute(line: string)
	local tokens, err = protocol.Tokenize(line)
	if tokens == nil then
		queueError(0, tostring(err))
		return
	end
	local word = string.sub(tokens[1], 2)
	local command = commands[word]
	if command == nil then
		queueError(parseId(tokens[2]) or 0, "unknown command " .. word)
		return
	end
	local id = 0
	if word == "GET" or word == "CALL" then
		local parsed = parseId(tokens[2])
		if parsed == nil then
			queueError(0, "bad id " .. tostring(tokens[2] or "?"))
			return
		end
		id = parsed
	end
	local ok, problem = pcall(command, tokens, id)
	if not ok then
		queueError(id, cleanError(problem))
	end
end

local function receiveLine(line: string)
	line = string.gsub(line, "[\r]+$", "")
	if line == "" then
		return
	end
	log("<", line)
	-- Before the handshake only @HELLO / @READY count. The rest, commands and
	-- text alike, was sent to an earlier connection (the sketch doesn't see the
	-- port close): it waited until the port opened again and can arrive cut
	-- in half or garbled while the port is reopened
	if not state.connected then
		local first = string.match(line, "^@(%a+)")
		if first ~= "HELLO" and first ~= "READY" then
			debugLog("ignored before handshake: " .. line)
			return
		end
	end
	if string.sub(line, 1, 1) ~= "@" then
		if state.echo then
			print("arduino: " .. line)
		end
		return
	end
	execute(line)
end

-- PUBLIC API

-- Starts the library on a Serial module. Options:
--   baudRate  serial speed (default 115200)
--   channel   CPU event channel bound to the serial (default 1, false = you bind it)
--   expose    list of module names the sketch can reach (default: all modules)
--   echo      print the sketch lines that aren't commands (default true)
--   scanTimeout  seconds arduino.Scan waits for the sketch on each port (default 3)
function lib.Begin(serial: any, options: { [string]: any }?)
	local opts = options or {}
	state.serial = serial
	state.echo = opts.echo ~= false
	state.scanTimeout = opts.scanTimeout or 3
	state.scan = nil
	state.connected = false
	state.handshaking = false
	state.queue = {}
	clearWatches()

	state.exposeSet = nil
	if type(opts.expose) == "table" then
		local set = {}
		for _, name in ipairs(opts.expose) do
			set[name] = true
		end
		state.exposeSet = set
	end

	serial.ReceiveMode = SerialReceiveMode and SerialReceiveMode.Lines or "Lines"
	serial.BaudRate = opts.baudRate or 115200

	local channel = opts.channel
	if channel == nil then
		channel = 1
	end
	if channel ~= false then
		local ok, err = pcall(function()
			local cpu = (CPU and CPU.GetSelf) and CPU.GetSelf() or gdt.CPU0
			cpu.EventChannels[channel] = serial
		end)
		if not ok then
			print("rg_arduino: can't bind event channel " .. tostring(channel) .. " (" .. cleanError(err) .. "), set it in the Multitool")
		end
	end

	if serial.IsActive then
		startHandshake()
	end
end

-- Handles an event of the Serial module; any other event is ignored.
-- Call it from the event channel function: arduino.Event(event)
function lib.Event(first: any, second: any?)
	local event = first
	if second ~= nil then
		event = second
	end
	if type(event) ~= "table" then
		return
	end
	local kind = event.Type
	if kind == "SerialIsActiveEvent" then
		if event.IsActive then
			startHandshake()
		else
			setDisconnected()
		end
	elseif kind == "SerialReceiveEvent" or (kind == nil and event.Lines ~= nil) then
		if type(event.Lines) == "table" then
			for _, line in ipairs(event.Lines) do
				receiveLine(tostring(line))
			end
		end
	end
end

-- Call every tick: handshake retries, watches, then writes the queued lines
function lib.Update()
	if state.serial == nil then
		return
	end
	if state.scan then
		updateScan()
	end
	if state.connected then
		pollWatches()
	elseif state.handshaking then
		local time = now()
		if time >= state.nextHello then
			state.nextHello = time + HELLO_INTERVAL
			queueLine("@HELLO " .. VERSION)
		end
	end
	flush()
end

-- Handler of the sketch message `name` (@MSG name ...), called with its values.
-- fn = nil removes it.
function lib.On(name: string, fn: any)
	state.handlers[name] = fn
end

-- Sends a named message to the sketch with the given values
function lib.Send(name: string, ...: any)
	if type(name) ~= "string" or name == "" or string.find(name, '[%s"]') then
		error("arduino.Send: bad message name", 2)
	end
	local args = table.pack(...)
	local words = { "@MSG " .. name }
	for i = 1, args.n do
		local text, typeName = protocol.Format(args[i])
		if text == nil then
			error("arduino.Send: can't send a " .. tostring(typeName), 2)
		end
		table.insert(words, text)
	end
	queueLine(table.concat(words, " "))
end

-- Lets the sketch read and write the fields of `tbl` (name.field) and call its
-- functions (name:Fn). It takes precedence over a module with the same name.
-- tbl = nil removes it.
function lib.Expose(name: string, tbl: any)
	if type(name) ~= "string" or not string.find(name, "^[%a_][%w_]*$") then
		error("arduino.Expose: bad name", 2)
	end
	state.exposed[name] = tbl
end

function lib.IsConnected(): boolean
	return state.connected
end

-- Looks for the board: tries the current port, then every available port, and
-- keeps the first one where the sketch answers. One round, run by arduino.Update;
-- with no answer the port goes back to where it was. Call it after arduino.Begin.
function lib.Scan()
	if state.serial == nil then
		error("arduino.Scan: call arduino.Begin first", 2)
	end
	if state.connected then
		state.scan = nil
		return
	end
	local startPort = state.serial.Port
	local available = state.serial:GetAvailablePorts()
	local ports = {}
	for _, port in ipairs(available) do
		if port == startPort then
			table.insert(ports, 1, port)
		else
			table.insert(ports, port)
		end
	end
	state.scan = { ports = ports, index = 0, startPort = startPort }
	if not scanNext() then
		finishScan(false)
	end
end

-- True while arduino.Scan is trying the ports
function lib.IsScanning(): boolean
	return state.scan ~= nil
end

-- Called when the sketch connects (also when it restarts). One callback only.
function lib.OnConnect(fn: any)
	state.onConnect = fn
end

-- Called when the serial connection closes. One callback only.
function lib.OnDisconnect(fn: any)
	state.onDisconnect = fn
end

-- Test hook: as if the serial had received these lines
function lib._testReceive(lines: { string })
	lib.Event({ Type = "SerialReceiveEvent", Lines = lines })
end

return lib

-- rg_arduino: protocol
--
-- Text side of the serial protocol (see extras/protocol.md):
--   Tokenize     splits a line into words, keeping quoted strings whole
--   ParseValue   one word into a Lua value
--   Format       a Lua value into one word
--   ParsePath    "Mod.Prop", "Mod.Prop[3]" or "Mod:Method" into its parts
--
-- Pure text work: it never touches the modules.

local protocol = {}

-- Raises an error that carries its message untouched (no "file:line:" prefix)
function protocol.Fail(message: string)
	error({ message = message }, 0)
end

-- Name of the type of a value, for error messages
function protocol.TypeName(value: any): string
	if typeof then
		return typeof(value)
	end
	return type(value)
end

-- Color, vec2 and vec3 are all Luau vectors (typeof "vector") with four
-- components: a Color keeps its alpha (A, 1-255 for any visible colour) in the
-- fourth one, a vector keeps 0 there. Their fields are read with constant
-- names: v.X works, v[name] doesn't for X, Y, Z.
local function vectorParts(value: any): (number?, number?, number?, number?)
	local ok, x, y, z, a = pcall(function()
		return value.X, value.Y, value.Z, value.A
	end)
	if ok and type(x) == "number" then
		return x, y, z, a
	end
	return nil
end

-- What a value is for the protocol: "number", "boolean", "nil", "string",
-- "color", "vec2", "vec3", or "other" (can't be sent).
-- A fully transparent colour (alpha 0) can't be told from a vector: it is
-- sent as a vector. A vec3 with Z = 0 is sent as a vec2.
local function classify(value: any): string
	local t = type(value)
	if t == "number" or t == "boolean" or t == "string" then
		return t
	end
	if value == nil then
		return "nil"
	end
	if protocol.TypeName(value) ~= "vector" then
		return "other"
	end
	local x, _, z, a = vectorParts(value)
	if x == nil then
		return "other"
	elseif a ~= nil and a > 0 then
		return "color"
	elseif z ~= nil and z ~= 0 then
		return "vec3"
	end
	return "vec2"
end

-- Channels of a colour (0-255)
local function channels(value: any): (number, number, number, number)
	local r, g, b, a = value.R, value.G, value.B, value.A
	local function clamp(v: number): number
		return math.max(0, math.min(255, math.floor(v + 0.5)))
	end
	return clamp(r), clamp(g), clamp(b), clamp(a)
end

local function formatNumber(value: number): string
	if value ~= value or value == math.huge or value == -math.huge then
		return "nil"
	end
	if value == math.floor(value) and math.abs(value) < 2 ^ 53 then
		return string.format("%d", value)
	end
	return string.format("%.9g", value)
end

local ESCAPES = { ['"'] = '\\"', ["\\"] = "\\\\", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t" }

-- Value into its protocol word. Returns the word, or nil and the type name
-- when the value can't be sent.
function protocol.Format(value: any): (string?, string?)
	local kind = classify(value)
	if kind == "number" then
		return formatNumber(value)
	elseif kind == "boolean" then
		return value and "true" or "false"
	elseif kind == "nil" then
		return "nil"
	elseif kind == "string" then
		return '"' .. string.gsub(value, '["\\\n\r\t]', ESCAPES) .. '"'
	elseif kind == "color" then
		local r, g, b, a = channels(value)
		if a == 255 then
			return string.format("#%02X%02X%02X", r, g, b)
		end
		return string.format("#%02X%02X%02X%02X", r, g, b, a)
	elseif kind == "vec2" then
		return "(" .. formatNumber(value.X) .. "," .. formatNumber(value.Y) .. ")"
	elseif kind == "vec3" then
		return "(" .. formatNumber(value.X) .. "," .. formatNumber(value.Y) .. "," .. formatNumber(value.Z) .. ")"
	end
	return nil, protocol.TypeName(value)
end

-- Splits a line into words. A word starting with a double quote runs to the
-- closing quote (a backslash escapes the next character). Returns the list,
-- or nil and a message.
function protocol.Tokenize(line: string): ({ string }?, string?)
	local tokens = {}
	local length = #line
	local i = 1
	while i <= length do
		local start = string.find(line, "[^ \t]", i)
		if not start then
			break
		end
		local stop = start
		if string.sub(line, start, start) == '"' then
			-- Quoted string: find the closing quote
			stop = start + 1
			local closed = false
			while stop <= length do
				local c = string.sub(line, stop, stop)
				if c == "\\" then
					stop += 2
				elseif c == '"' then
					closed = true
					break
				else
					stop += 1
				end
			end
			if not closed then
				return nil, "unterminated string"
			end
		else
			stop = (string.find(line, "[ \t]", start) or (length + 1)) - 1
		end
		table.insert(tokens, string.sub(line, start, stop))
		i = stop + 1
	end
	return tokens, nil
end

local UNESCAPES = { n = "\n", r = "\r", t = "\t" }

local function parseNumber(text: string): number?
	-- First character check keeps out "nan", "inf" and hexadecimal forms
	if not string.find(text, "^[%+%-]?[%d%.]") or string.find(text, "[xX]") then
		return nil
	end
	local n = tonumber(text)
	if n == nil or n ~= n or n == math.huge or n == -math.huge then
		return nil
	end
	return n
end

-- One word into a value. Raises an error "bad value <word>" when it can't.
function protocol.ParseValue(token: string): any
	if token == "nil" then
		return nil
	elseif token == "true" then
		return true
	elseif token == "false" then
		return false
	end

	local first = string.sub(token, 1, 1)
	if first == '"' then
		if #token < 2 or string.sub(token, -1) ~= '"' then
			protocol.Fail("bad value " .. token)
		end
		local inner = string.sub(token, 2, -2)
		-- One pass, so "\\n" stays a backslash followed by n
		return (string.gsub(inner, "\\(.)", function(c)
			return UNESCAPES[c] or c
		end))
	elseif first == "#" then
		local hex = string.sub(token, 2)
		if (#hex ~= 6 and #hex ~= 8) or string.find(hex, "[^%x]") then
			protocol.Fail("bad value " .. token)
		end
		local r = tonumber(string.sub(hex, 1, 2), 16)
		local g = tonumber(string.sub(hex, 3, 4), 16)
		local b = tonumber(string.sub(hex, 5, 6), 16)
		if #hex == 8 then
			return ColorRGBA(r, g, b, tonumber(string.sub(hex, 7, 8), 16))
		end
		return Color(r, g, b)
	elseif first == "(" then
		if string.sub(token, -1) ~= ")" then
			protocol.Fail("bad value " .. token)
		end
		local numbers = {}
		for part in string.gmatch(string.sub(token, 2, -2) .. ",", "([^,]*),") do
			local n = parseNumber(part)
			if n == nil then
				protocol.Fail("bad value " .. token)
			end
			table.insert(numbers, n)
		end
		if #numbers == 2 then
			return vec2(numbers[1], numbers[2])
		elseif #numbers == 3 then
			return vec3(numbers[1], numbers[2], numbers[3])
		end
		protocol.Fail("bad value " .. token)
	end

	local n = parseNumber(token)
	if n == nil then
		protocol.Fail("bad value " .. token)
	end
	return n
end

-- Parses the words from index `first` on into values. Returns a packed table
-- ({ n = count, ... }) so nils are kept.
function protocol.ParseValues(tokens: { string }, first: number): { [any]: any }
	local values = { n = 0 }
	for i = first, #tokens do
		values.n += 1
		values[values.n] = protocol.ParseValue(tokens[i])
	end
	return values
end

-- Path into its parts: { module = "Led0", member = "State", kind = "property" }
-- or kind = "method"; `index` is set for "Mod.Prop[i]". Returns nil and a
-- message when the path is malformed.
function protocol.ParsePath(path: string): ({ [string]: any }?, string?)
	local module, separator, member, index = string.match(path, "^([%a_][%w_]*)([%.:])([%a_][%w_]*)%[(%d+)%]$")
	if module then
		if separator == ":" then
			return nil, "bad path " .. path
		end
		return { module = module, member = member, kind = "property", index = tonumber(index) }, nil
	end
	module, separator, member = string.match(path, "^([%a_][%w_]*)([%.:])([%a_][%w_]*)$")
	if not module then
		return nil, "bad path " .. path
	end
	return { module = module, member = member, kind = (separator == ":") and "method" or "property" }, nil
end

return protocol

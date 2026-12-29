-- Discord associates each monitor with a playback stream. Sending audio
-- through a monitor whose player has paused can cause runaway processing.
-- Use only the monitor of the continuous silent player on A2.
local utils = require("linking-utils")
local common = require("common-utils")

local function fields()
  -- WirePlumber resolves configuration files from XDG_CONFIG_HOME/wireplumber.
  -- Read the adjacent, atomically published mixer file as data, never code.
  local conf = Conf("../LocalAudio/layout.json", {
    ["as-section"] = "audio.matrix.layout", ["no-fragments"] = true
  })
  if conf:open() then return end
  local section = conf:get_section_as_json("audio.matrix.layout")
  if not section or not section:is_object() then return end
  return section:parse()
end

local function capture(props)
  return props["media.class"] == "Stream/Input/Audio" and
    (props["node.name"] == "discord_capture" or props["application.name"] == "discord_capture")
end

SimpleEventHook {
  name = "linking/discord-a2",
  before = "linking/find-defined-target",
  interests = { EventInterest { Constraint { "event.type", "=", "select-target" } } },
  execute = function(event)
    local _, om, stream, props, flags = utils:unwrap_select_target_event(event)
    if not capture(props) then return end
    -- Explicit opt-out releases normal Discord capture immediately. A
    -- missing player or a temporarily unavailable bus is never an opt-out.
    local metadata = common.get_default_metadata_object()
    local mode = metadata and metadata:find(0, "audio.matrix.discord.a2")
    if mode == "false" then return end
    if not mode then
      -- WirePlumber may independently restart and forget session metadata.
      local layout = fields()
      if layout and layout.version == 1 and layout.a2 == false then return end
    end

    -- PulseAudio's monitor-stream index is the requested player's serial.
    -- Never substitute an arbitrary app, an older capture, or the default mic.
    local player, sink
    local serial = tonumber(props["object.serial"])
    for item in om:iterate { type = "SiLinkable" } do
      local other = item.properties
      if other["media.class"] == "Audio/Sink" and other["node.name"] == "bus_stream" then
        sink = item
      elseif other["media.class"] == "Stream/Output/Audio" and
             other["node.name"] == "matrix_discord_clock" and
             other["application.process.binary"] == "pacat" and
             other["target.object"] == "bus_stream" and
             other["object.serial"] == props["target.object"] then
        player = item
      elseif capture(other) and other["target.object"] == props["target.object"] and
             serial and (tonumber(other["object.serial"]) or math.huge) < serial then
        event:stop_processing()
        return
      end
    end

    if not player or not sink then
      event:stop_processing()
      -- The player may have exited before Discord removes its monitor.
      if flags.peer_id then stream:get_associated_proxy("node"):request_destroy() end
      return
    end
    flags.has_defined_target = true
    flags.has_node_defined_target = true
    flags.can_passthrough = false
    event:set_data("target", sink)
  end
}:register()

-- Initial playback policy only. Explicit application destinations, saved
-- targets and existing links have priority. The mixer handles later changes
-- (such as a new tab title), manual overrides, and A2 consent.
local function privateSend(bus)
  -- The graph service installs the saved pre-fader mute before it publishes
  -- the filter. A missing link alone can also mean A2 is still starting.
  local node = common.get_object_manager("node"):lookup {
    Constraint { "node.name", "=", "bus_" .. bus .. "_stream_in", type = "pw" }
  }
  if not node then return end
  for param in node:iterate_params("Props") do
    local props = common.parseParam(param, "Props")
    local values = props and props.params
    if type(values) == "table" then
      for i = 1, #values - 1, 2 do
        if values[i] == "pre:Mult" then return values[i + 1] == 0 end
      end
    end
  end
end

local function initialBus(props)
  -- Fluxer can open extra playback streams without the destination picked
  -- in its settings. Keep them on Chat even before the first layout save.
  local app = string.lower(props["application.name"] or "")
  local binary = string.lower(props["application.process.binary"] or "")
  local fallback
  if binary == "fluxer" or (binary == "" and app == "fluxer") then
    fallback = "bus_chat"
  end
  local layout = fields()
  if not layout or layout.version ~= 1 or type(layout.rules) ~= "table" or
      type(layout.buses) ~= "table" then return fallback end
  local buses = {}
  for _, bus in ipairs(layout.buses) do
    if type(bus) == "table" and type(bus.id) == "string" then buses[bus.id] = true end
  end
  local title = string.lower(props["media.name"] or ""):match("^%s*(.-)%s*$")
  if title == "playback" or title == "audio stream" then title = "" end
  local possible = {}
  local best, score, length = nil, 0, 0
  for _, rule in ipairs(layout.rules) do
    if type(rule) == "table" and buses[rule.bus] and
        type(rule.app or "") == "string" and type(rule.binary or "") == "string" and
        type(rule.title or "") == "string" then
      local a = string.lower(rule.app or "")
      local b = string.lower(rule.binary or "")
      local t = string.lower(rule.title or "")
      local conditions = (a ~= "" and 1 or 0) + (b ~= "" and 1 or 0) + (t ~= "" and 1 or 0)
      local chars = utf8.len(t) or #t
      if conditions > 0 and (a == "" or a == app) and (b == "" or b == binary) then
        if layout.a2 and title == "" and t ~= "" and conditions > 1 then
          -- Scope the precaution to this application or executable. A
          -- title-only rule cannot identify an arbitrary unnamed player.
          table.insert(possible, { bus = rule.bus, score = conditions, length = chars })
        elseif (conditions > score or (conditions == score and chars > length)) and
            (t == "" or string.find(title, t, 1, true)) then
          best, score, length = rule.bus, conditions, chars
        end
      end
    end
  end
  -- A generic title may turn into a private call after playback starts.
  -- Keep a private browser fallback if there is one. Otherwise start on
  -- the strongest compatible private rule, never timing out into A2.
  if #possible > 0 and not (best and privateSend(best)) then
    local private, waiting
    for _, candidate in ipairs(possible) do
      if candidate.bus ~= best and (candidate.score > score or
          (candidate.score == score and candidate.length > length)) then
        local muted = privateSend(candidate.bus)
        if muted then
          private, score, length = candidate.bus, candidate.score, candidate.length
        elseif muted == nil then
          waiting = true
        end
      end
    end
    if private then return "bus_" .. private end
    if waiting then return nil, true end
  end
  if best then return "bus_" .. best end
  return fallback
end

SimpleEventHook {
  name = "linking/audio-matrix-initial-route",
  after = { "linking/find-defined-target", "linking/find-filter-target",
            "linking/find-media-role-target", "linking/find-media-role-sink-target" },
  before = "linking/find-default-target",
  interests = { EventInterest { Constraint { "event.type", "=", "select-target" } } },
  execute = function(event)
    local _, om, stream, props, flags, selected = utils:unwrap_select_target_event(event)
    if selected or props["media.class"] ~= "Stream/Output/Audio" or
        props["node.target"] or props["target.object"] or props["node.link-group"] then return end
    local name = props["node.name"] or ""
    if string.sub(name, 1, 7) == "matrix_" or string.sub(name, 1, 4) == "bus_" then return end
    local metadata = common.get_default_metadata_object()
    if metadata and (metadata:find(props["node.id"], "target.object") or
        metadata:find(props["node.id"], "target.node")) then return end
    if flags.peer_id or flags.was_handled then
      if flags.matrix_initial and flags.peer_id then event:stop_processing() end
      return
    end
    local node = stream:get_associated_proxy("node")
    if not node then return end
    local bus, waiting = initialBus(node.properties)
    if waiting then event:stop_processing() return end
    if not bus then return end
    for item in om:iterate { type = "SiLinkable" } do
      local other = item.properties
      if other["media.class"] == "Audio/Sink" and other["node.name"] == bus and
          utils.canLink(props, item) then
        flags.matrix_initial = true
        flags.has_defined_target = true
        flags.has_node_defined_target = false
        flags.can_passthrough = false
        event:set_data("target", item)
        return
      end
    end
    -- A matched destination may still be starting. Do not briefly send the
    -- stream to a different bus while waiting for it to appear.
    event:stop_processing()
  end
}:register()

-- An application gain stage belongs to exactly one playback stream. Guard
-- even a requested move and any fallback the session manager has picked.
SimpleEventHook {
  name = "linking/audio-matrix-stream-owner",
  after = "linking/find-best-target",
  before = "linking/prepare-link",
  interests = { EventInterest { Constraint { "event.type", "=", "select-target" } } },
  execute = function(event)
    local _, om, stream, props, flags, chosen = utils:unwrap_select_target_event(event)
    if not chosen or props["media.class"] ~= "Stream/Output/Audio" then return end
    local function private(item)
      return string.sub(item.properties["node.name"] or "", 1, 12) == "matrix_gain_"
    end
    if not private(chosen) then return end
    local dest = chosen:get_associated_proxy("node")
    local source = stream:get_associated_proxy("node")
    local owner = dest and dest.properties["audio.matrix.owner"]
    if owner and source and owner == source.properties["object.serial"] then return end
    -- Do not tear down a working link for an unauthorized reassignment.
    if flags.peer_id then event:stop_processing() return end
    local fallback = utils.findDefaultLinkable(stream)
    if fallback and not private(fallback) and utils.canLink(props, fallback) then
      flags.has_defined_target = false
      flags.has_node_defined_target = false
      flags.can_passthrough = false
      event:set_data("target", fallback)
    else
      event:stop_processing()
    end
  end
}:register()

-- Fluxer keeps its private sinks around after the share ends. Only its
-- live monitor reader belongs to the share. Voice Mic is a different input.
local function fluxerTarget(stream, props)
  if props["media.class"] ~= "Stream/Input/Audio" then return end
  local name = (props["node.name"] or ""):match("^(fluxer%-direct%-capture%-%d+%-%d+)%-stream$")
  if not name or props["target.object"] ~= name then return end
  local node = stream:get_associated_proxy("node")
  if node and common.parseBool(node.properties["stream.capture.sink"]) and
      node.properties["media.name"] == "fluxer-direct-capture" then
    return name, node.properties["client.id"]
  end
end

local function fluxerA2()
  local layout = fields()
  return not (layout and layout.version == 1 and layout.a2 == false)
end

SimpleEventHook {
  name = "linking/fluxer-a2",
  before = "linking/find-defined-target",
  interests = { EventInterest { Constraint { "event.type", "=", "select-target" } } },
  execute = function(event)
    local source, om, stream, props, flags = utils:unwrap_select_target_event(event)
    if not fluxerTarget(stream, props) then return end
    if flags.fluxerSwitch then event:stop_processing() return end

    -- Sinks are pooled and reused. A new reader, not a new sink or a
    -- changing port number, identifies the most recent share.
    local sinks, readers, mix = {}, {}, nil
    for item in om:iterate { type = "SiLinkable" } do
      local p = item.properties
      if p["media.class"] == "Audio/Sink/Internal" and p["node.name"] then
        sinks[p["node.name"]] = item
      elseif p["node.name"] == "bus_stream" and p["media.class"] == "Audio/Sink" then
        mix = item
      elseif p["media.class"] == "Stream/Input/Audio" then
        local name, client = fluxerTarget(item, p)
        if name then
          table.insert(readers, {item = item, name = name, client = client})
        end
      end
    end
    local sink, latest, serial, occupied = nil, nil, -1, false
    for _, reader in ipairs(readers) do
      local item = reader.item
      local candidate = sinks[reader.name]
      local node = candidate and candidate:get_associated_proxy("node")
      local owner = node and node.properties["client.id"]
      if node and (not owner or owner == reader.client) then
        if item.id == stream.id then sink = candidate end
        local stamp = tonumber(item.properties["object.serial"]) or item.id
        if stamp > serial then latest, serial = item.id, stamp end
      end
      if item.id ~= stream.id and mix then
        local other = utils:get_flags(item.id)
        if other.peer_id == mix.id or other.fluxerSwitch then occupied = true end
      end
    end
    local target = sink
    if fluxerA2() then
      -- Release the previous reader before the next one acquires A2.
      -- Waiting readers stay silent and never fall back to native or mic.
      target = latest == stream.id and mix or nil
      if target and occupied and flags.peer_id ~= mix.id then target = nil end
    end
    if not sink or (target and not utils.canLink(props, target)) then target = nil end

    -- The reader sets dont-move and dont-reconnect. The stock policy would
    -- ignore a metadata move or destroy an already handled reader on loss.
    -- Release only its previous monitor and let the standard link hook
    -- negotiate channels again after PipeWire confirms the unlink.
    if flags.peer_id then
      event:stop_processing()
      if target and flags.peer_id == target.id then return end
      local link = utils.lookupLink(stream.id, flags.peer_id)
      flags.peer_id = nil
      flags.fluxerSwitch = true
      if link then link:remove() end
      Core.sync(function()
        flags.fluxerSwitch = nil
        source:call("schedule-rescan", "linking")
      end)
      return
    end
    if not target then event:stop_processing() return end
    flags.was_handled = nil
    flags.has_defined_target = true
    flags.has_node_defined_target = true
    flags.can_passthrough = false
    event:set_data("target", target)
  end
}:register()

-- The graph host announces the new mode before the layout is committed.
-- Never release native audio on a tentative disable, including on rollback.
local pendingMode
SimpleEventHook {
  name = "linking/fluxer-a2-changed",
  interests = { EventInterest {
    Constraint { "event.type", "=", "metadata-changed" },
    Constraint { "metadata.name", "=", "default" },
    Constraint { "event.subject.key", "=", "audio.matrix.discord.a2" },
  } },
  execute = function(event)
    local source = event:get_source()
    if pendingMode then pendingMode:destroy() end
    local attempts = 0
    local function check()
      local metadata = common.get_default_metadata_object()
      local mode = metadata and metadata:find(0, "audio.matrix.discord.a2")
      if mode and mode ~= tostring(fluxerA2()) and attempts < 60 then
        attempts = attempts + 1
        pendingMode = Core.timeout_add(100, check)
        return
      end
      pendingMode = nil
      source:call("schedule-rescan", "linking")
    end
    check()
  end
}:register()

-- Advertise the running policy rather than the presence of the installed
-- files. The default metadata disappears with this WirePlumber session.
local function advertise()
  local metadata = common.get_default_metadata_object()
  if metadata then metadata:set(0, "audio.matrix.policy.version", "Spa:String", "3") end
end
SimpleEventHook {
  name = "audio-matrix/policy-ready",
  interests = { EventInterest {
    Constraint { "event.type", "=", "metadata-added" },
    Constraint { "metadata.name", "=", "default" },
  } },
  execute = advertise
}:register()
advertise()

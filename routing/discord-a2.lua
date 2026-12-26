-- Discord associates each monitor with a playback stream. Sending audio
-- through a monitor whose player has paused can cause runaway processing.
-- Use only the monitor of the continuous silent player on A2.
local utils = require("linking-utils")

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

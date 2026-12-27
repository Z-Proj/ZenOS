-- mod-version:3
local core = require "core"
local command = require "core.command"
local keymap = require "core.keymap"

local serial = 0

local function pick(mode, title, done)
  serial = serial + 1
  local out = string.format("/.qtfm_xl_%d_%d", os.time(), serial)
  os.remove(out)
  local proc = process.start({ "/bin/qtfm", mode, "--title", title, "--out", out })
  if not proc then
    core.error("Cannot start Files")
    return
  end
  core.add_thread(function()
    while proc:running() do coroutine.yield(0.1) end
    local file = io.open(out, "r")
    if not file then return end
    local path = file:read("*l")
    file:close()
    os.remove(out)
    if path and path ~= "" then
      core.try(done, path)
      core.redraw = true
    end
  end)
end

command.add(nil, {
  ["qtfm:open-file"] = function()
    pick("--open", "Open file", function(path)
      core.root_view:open_doc(core.open_doc(path))
    end)
  end,
  ["qtfm:open-folder"] = function()
    pick("--folder", "Open folder", function(path)
      core.confirm_close_docs(core.docs, function()
        core.open_folder_project(path)
      end)
    end)
  end,
})

command.add("core.docview", {
  ["qtfm:save-as"] = function(view)
    local doc = view.doc
    pick("--save", "Save as", function(path)
      doc:save(path, path)
    end)
  end,
})

keymap.add({
  ["ctrl+o"] = "qtfm:open-file",
  ["ctrl+shift+o"] = "qtfm:open-folder",
  ["ctrl+shift+s"] = "qtfm:save-as",
})

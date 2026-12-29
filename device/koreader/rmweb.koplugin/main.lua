--[[
"Open in rmweb" in KOReader's popup for web links (reMarkable Paper Pro, KOReader run from AppLoad).

KOReader cannot start an AppLoad window itself, so the address goes through xovi-message-broker's pipe to
device/xochitl/rmweb-koreader.qmd, which opens it in rmweb. KOReader stays open behind it.
Checked against KOReader v2026.07.1.
--]]
local InfoMessage = require("ui/widget/infomessage")
local UIManager = require("ui/uimanager")
local WidgetContainer = require("ui/widget/container/widgetcontainer")
local ffi = require("ffi")
require("ffi/posix_h")
local C = ffi.C

local PIPE = "/run/xovi-mb"
local MAX_URL = 1000 -- the broker reads at most 1024 bytes, signal name included

local Rmweb = WidgetContainer:extend{
    name = "rmweb",
    is_doc_only = true,
}

-- One http(s) address on one line, or nil. The link comes from the book, so it is untrusted.
function Rmweb.cleanUrl(url)
    if type(url) ~= "string" then return nil end
    url = url:gsub("^%s+", ""):gsub("%s+$", ""):gsub(" ", "%%20")
    if not url:lower():match("^https?://[^/]") or url:find("%c") then return nil end
    return url
end

-- O_NONBLOCK: opening a pipe that nobody reads would otherwise freeze KOReader.
function Rmweb.send(line)
    local fd = C.open(PIPE, bit.bor(C.O_WRONLY, C.O_NONBLOCK))
    if fd < 0 then return false end
    local n = C.write(fd, line, #line)
    C.close(fd)
    return tonumber(n) == #line
end

function Rmweb.open(url)
    local problem
    if #url > MAX_URL then
        problem = "This address is too long to hand over to rmweb."
    elseif not Rmweb.send("urmwebOpen:" .. url .. "\n") then
        problem = "Could not reach the home screen to start rmweb."
    end
    UIManager:show(InfoMessage:new{ text = problem or "Opening rmweb…", timeout = not problem and 3 or nil })
end

function Rmweb:init()
    if not (self.ui and self.ui.link) then return end
    self.ui.link:addToExternalLinkDialog("05_rmweb", function(this, link_url)
        local url = Rmweb.cleanUrl(link_url)
        return {
            text = "Open in rmweb",
            callback = function()
                UIManager:close(this.external_link_dialog)
                Rmweb.open(url)
            end,
            show_in_dialog_func = function() return url ~= nil end,
        }
    end)
end

-- "Add to Wallabag" is of no use until a Wallabag server is set up. All plugins are loaded by now.
function Rmweb:onReaderReady()
    local wallabag = self.ui.wallabag
    if wallabag and (wallabag.server_url or "") == "" then
        self.ui.link:removeFromExternalLinkDialog("25_wallabag")
    end
end

return Rmweb

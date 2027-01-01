-- Scripts/Weapons/Zoom.lua
--
-- ONE JOB: the zoomed-in view while a weapon aims. It narrows the player's camera, slows
-- the mouse down by the same amount and slows walking, then puts it all back exactly as
-- it was. Weapon.lua decides when: see Aim Zoom there.
--
-- It only holds a class, so it isn't attached to anything.

-- The Player Controller's speeds, all slowed alike.
local SPEEDS = { "speed", "runningSpeed", "strafeSpeed", "runningStrafeSpeed" }

class Zoom
    Entity player
    any before          -- the numbers as they were, while zoomed in. nil when it isn't

    function Zoom(player)
        self.player = player
    end

    -- `zoom` is how many times closer things look, and `walk` the share of the walking
    -- speed that's left. 1 and 1 is no zoom at all.
    function Set(zoom, walk)
        local camera, controller = Aim.Camera(self.player), self.player.playerController
        if self.before == nil then
            if zoom == 1 and walk == 1 then return end
            local before = { fov = camera.fov, sensitivityX = controller.sensitivityX, sensitivityY = controller.sensitivityY }
            for _, name in ipairs(SPEEDS) do before[name] = controller[name] end
            self.before = before
        end

        local before = self.before
        if zoom == 1 and walk == 1 then
            camera.fov = before.fov
            self.before = nil
        else
            camera.fov = math.deg(2 * math.atan(math.tan(math.rad(before.fov) / 2) / zoom))
        end
        controller.sensitivityX = before.sensitivityX / zoom
        controller.sensitivityY = before.sensitivityY / zoom
        for _, name in ipairs(SPEEDS) do controller[name] = before[name] * walk end
    end
end

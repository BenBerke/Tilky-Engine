-- Test only, never shipped: the player as the Create Camera Entity button leaves it, with no
-- Camera of its own. Not run by itself: append it to ViewFeel.lua in a copy of the kit, write
-- Aim.Camera(entity) for entity.camera in the other tests, and they all run with a Camera Entity.

function Start()
    local own = entity.camera
    local cam = Game.CreateEntity()
    cam.name = "Camera"
    cam:AddComponent(Component.Camera)
    cam.transform.position = entity.transform.position + Vector3(0, entity.playerController.eyeHeight, 0)
    cam:SetParent(entity)
    cam.camera.yaw, cam.camera.pitch, cam.camera.fov = own.yaw, own.pitch, own.fov
    entity.playerController.cameraEntity = cam
    entity:RemoveComponent(Component.Camera)
    cam.camera.isActive = true
    Debug.LogWarning("CAMSETUP " .. tostring(entity.camera == nil and Aim.Camera(entity) ~= nil))
end

declare extern type Vector2 with
    x: number
    y: number
    read length: number
    read lengthSquared: number
    read normalized: Vector2
    __add: (self: Vector2, other: Vector2) -> Vector2
    __sub: (self: Vector2, other: Vector2) -> Vector2
    __mul: (self: Vector2, other: Vector2 | number) -> Vector2
    __div: (self: Vector2, other: Vector2 | number) -> Vector2
    __unm: (self: Vector2) -> Vector2
end
declare extern type Vector3 with
    read x: number
    read y: number
    read z: number
    read length: number
    read lengthSquared: number
    read normalized: Vector3
    __add: (self: Vector3, other: Vector3) -> Vector3
    __sub: (self: Vector3, other: Vector3) -> Vector3
    __mul: (self: Vector3, other: Vector3 | number) -> Vector3
    __div: (self: Vector3, other: Vector3 | number) -> Vector3
    __unm: (self: Vector3) -> Vector3
end
declare extern type Vector4 with
    x: number
    y: number
    z: number
    w: number
    __add: (self: Vector4, other: Vector4) -> Vector4
    __sub: (self: Vector4, other: Vector4) -> Vector4
    __mul: (self: Vector4, other: Vector4 | number) -> Vector4
    __div: (self: Vector4, other: Vector4 | number) -> Vector4
    __unm: (self: Vector4) -> Vector4
end
declare extern type AudioSource with
    read isValid: boolean
    offset: Vector3
    read name: string
    soundFileName: string
    pitch: number
    gain: number
    looping: boolean
    playOnStart: boolean
    referenceDistance: number
    maxDistance: number
    rollOffFactor: number
    innerConeAngle: number
    outerConeAngle: number
    outerGain: number
    @checked function ClearSoundFileName(self): ()
    @checked function Play(self): ()
    @checked function Stop(self): ()
    @checked function Pause(self): ()
    @checked function Resume(self): ()
    @checked function IsPlaying(self): (boolean)
    @checked function SetSourcePosition(self, position: (Vector3)): ()
end
declare extern type Rigidbody with
    read isValid: boolean
    isGrounded: boolean
    isStatic: boolean
    mass: number
    gravityScale: number
    friction: number
    velocity: Vector3
    @checked function AddVelocity(self, velocity: (Vector3)): ()
    @checked function AddImpulse(self, impulse: (Vector3)): ()
    @checked function Stop(self): ()
end
declare extern type Model with
    read isValid: boolean
    offset: Vector3
    fileName: string
    color: Vector3
    drawAsViewModel: boolean
    culling: string
    shadow: string
    @checked function ClearFileName(self): ()
end
declare extern type Light with
    read isValid: boolean
    isActive: boolean
    isSpot: boolean
    color: Vector3
    intensity: number
    range: number
    innerAngle: number
    outerAngle: number
    offset: Vector3
    castShadows: boolean
end
declare extern type ParticleEmitter with
    read isValid: boolean
    read isPlaying: boolean
    isActive: boolean
    loop: boolean
    duration: number
    rate: number
    burstMin: number
    burstMax: number
    offset: Vector3
    direction: Vector3
    spread: number
    speedMin: number
    speedMax: number
    gravity: number
    drag: number
    lifetimeMin: number
    lifetimeMax: number
    sizeMin: number
    sizeMax: number
    sizeEnd: number
    colorStart: Vector4
    colorEnd: Vector4
    bounciness: number
    @checked function Play(self): ()
    @checked function Stop(self): ()
    @checked function Emit(self, count: (number?), position: (Vector3?), direction: (Vector3?)): (number)
end
declare extern type Flipbook with
    read isValid: boolean
    read isPlaying: boolean
    flipbookFileName: string
    speed: number
    read current: string
    read currentIndex: number?
    @checked function Play(self, flipbook: (string | number?), restart: (boolean?)): (boolean)
    @checked function ForcePlay(self, flipbook: (string | number?), restart: (boolean?)): (boolean)
    @checked function IsPlaying(self, flipbook: (string | number?)): (boolean)
    @checked function Pause(self): ()
    @checked function Resume(self): ()
    @checked function Stop(self): ()
    @checked function SetFrame(self, frameName: (string)): ()
    @checked function GetFrame(self): (string)
end
declare extern type ModelAnimation with
    read isValid: boolean
    read isPlaying: boolean
    fileName: string
    speed: number
    time: number
    read length: number
    read current: string
    read clip: string
    read currentIndex: number?
    @checked function Play(self, clip: (string | number?), restart: (boolean?)): (boolean)
    @checked function ForcePlay(self, clip: (string | number?), restart: (boolean?)): (boolean)
    @checked function IsPlaying(self, clip: (string | number?)): (boolean)
    @checked function Pause(self): ()
    @checked function Resume(self): ()
    @checked function Stop(self): ()
end
declare extern type Pathfinder with
    read isValid: boolean
    isActive: boolean
    read hasArrived: boolean
    read input: number
    read destination: Vector3
    read target: Entity?
    offset: Vector3
    speed: number
    range: number
    isAirEntity: boolean
    isRangedEntity: boolean
    keepMovingInRange: boolean
    canDropOff: boolean
    opensDoors: boolean
    facing: number
    turning: number
    chaseStep: number
    holdMinSteps: number
    holdMaxSteps: number
    deadzone: number
    swapChance: number
    floatSpeed: number
    floatRatio: number
    pushFriction: number
    stuckTime: number
    read isMoving: boolean
    read isStuck: boolean
    read holdTimeLeft: number
    read moveDirection: Vector3
    @checked function SetDestination(self, position: (Vector3)): ()
    @checked function SetTarget(self, entity: (Entity), offset: (Vector3?)): ()
    @checked function Stop(self): ()
    @checked function Resume(self): ()
    @checked function Pause(self, seconds: (number)): ()
    @checked function PickNewDirection(self): ()
end
declare extern type MonsterAI with
    read isValid: boolean
    isActive: boolean
    read state: number
    health: number
    walkFlipbook: string
    attackFlipbook: string
    dieFlipbook: string
    read target: Entity?
    read canSeeTarget: boolean
    sightFov: number
    sightRange: number
    nearRange: number
    lookInterval: number
    chaseStep: number
    reactionTime: number
    meleeRange: number
    missileMinRange: number
    missileMaxRange: number
    missileDistanceOffset: number
    missileDistanceScale: number
    missileDistanceCap: number
    attackPause: number
    painChance: number
    painPause: number
    targetLockTime: number
    activeChance: number
    hasMelee: boolean
    hasMissile: boolean
    hearing: boolean
    ambush: boolean
    aggressive: boolean
    infights: boolean
    drivePathfinder: boolean
    faceTargetOnAttack: boolean
    @checked function Wake(self, target: (Entity)): ()
    @checked function Sleep(self): ()
    @checked function Hurt(self, attacker: (Entity?), damage: (number?)): ()
end
declare extern type Collider with
    read isValid: boolean
    offset: Vector3
    type: number
    isActive: boolean
    isTrigger: boolean
    scale: Vector3
    stepSize: number
    maxSlope: number
    meshFile: string
    simplify: number
end
declare extern type PlayerController with
    read isValid: boolean
    isActive: boolean
    speed: number
    runningSpeed: number
    strafeSpeed: number
    runningStrafeSpeed: number
    canOnlyRunForwards: boolean
    alwaysRun: boolean
    canJump: boolean
    jumpPower: number
    eyeHeight: number
    cameraEntity: Entity?
    cameraOffset: Vector3
    view: number
    cameraDistance: number
    cameraHeight: number
    shoulderOffset: number
    cameraCollision: boolean
    bodyFacing: number
    turnSpeed: number
    turnBodyWithView: boolean
    hideOwnBody: boolean
    idleAnimation: string
    walkAnimation: string
    runAnimation: string
    crouchAnimation: string
    crouchWalkAnimation: string
    jumpAnimation: string
    fallAnimation: string
    interactAnimation: string
    viewBob: boolean
    viewBobAmount: number
    viewBobSpeed: number
    airJumps: number
    airJumpPower: number
    stayOnSteps: boolean
    variableJumpHeight: boolean
    shortJumpMultiplier: number
    canCrouch: boolean
    toggleCrouch: boolean
    crouchHeight: number
    crouchSpeed: number
    crouchTime: number
    strafeTilt: boolean
    strafeTiltAmount: number
    turnTilt: boolean
    turnTiltAmount: number
    tiltSpeed: number
    sideBob: boolean
    sideBobAmount: number
    fallTilt: boolean
    fallTiltAmount: number
    fallSway: boolean
    fallSwayAmount: number
    fallSwaySpeed: number
    landingKick: boolean
    landingKickAmount: number
    landingKickSpeed: number
    fullFallSpeed: number
    runFov: boolean
    runFovAmount: number
    runFovSpeed: number
    read isCrouching: boolean
    friction: number
    airControl: number
    sensitivityX: number
    sensitivityY: number
    read velocity: Vector3
    read currentSpeed: number
    read currentEyeHeight: number
end
declare extern type Camera with
    read isValid: boolean
    isActive: boolean
    yaw: number
    pitch: number
    fov: number
    aspectRatio: number
    nearPlane: number
    farPlane: number
    viewModelFov: number
    viewModelDrawOrder: number
    positionOffset: Vector3
    rotationOffset: Vector3
    read forward: Vector3
    read target: Vector3
    @checked function Raycast(self, length: (number?), requireCollider: (boolean?), rayType: (number?), requiredTags: ({string}?), ignoredTags: ({string}?)): ({[any]: any})
    @checked function GetEyePosition(self): (Vector3)
    @checked function ViewModelToWorld(self, point: (Vector3)): (Vector3)
    @checked function WorldToScreen(self, point: (Vector3)): (Vector2?)
    @checked function ScreenToRay(self, x: (number), y: (number)): (Vector3, Vector3)
end
declare extern type UITransform with
    read isValid: boolean
    anchorMin: Vector2
    anchorMax: Vector2
    pivot: Vector2
    position: Vector2
    scale: Vector2
    rotation: number
    opacity: number
    read resolvedPosition: Vector2
    read resolvedSize: Vector2
    read resolvedRotation: number
    read resolvedOpacity: number
end
declare extern type UISprite with
    read isValid: boolean
    textureIndex: string
    color: Vector4
    isActive: boolean
    drawOrder: number
    fillWhenEmpty: boolean
    fillMode: number
    fillOrigin: number
    fillClockwise: boolean
    fillAmount: number
    fillMax: number
    keepAspect: boolean
    tiled: boolean
    tileScale: number
    flipX: boolean
    flipY: boolean
    scrollSpeed: Vector2
end
declare extern type UIButton with
    read isValid: boolean
    interactable: boolean
    read isHovered: boolean
    read isPressed: boolean
    normalColor: Vector4
    hoverColor: Vector4
    pressedColor: Vector4
    disabledColor: Vector4
    normalTexture: string
    hoverTexture: string
    pressedTexture: string
    disabledTexture: string
    hoverSound: string
    clickSound: string
end
declare extern type UIToggle with
    read isValid: boolean
    state: boolean
    interactable: boolean
    read isHovered: boolean
    read isPressed: boolean
    offNormalColor: Vector4
    offHoverColor: Vector4
    offPressedColor: Vector4
    offDisabledColor: Vector4
    offNormalTexture: string
    offHoverTexture: string
    offPressedTexture: string
    offDisabledTexture: string
    onNormalColor: Vector4
    onHoverColor: Vector4
    onPressedColor: Vector4
    onDisabledColor: Vector4
    onNormalTexture: string
    onHoverTexture: string
    onPressedTexture: string
    onDisabledTexture: string
    hoverSound: string
    clickSound: string
end
declare extern type UIText with
    read isValid: boolean
    text: string
    prefix: string
    suffix: string
    font: string
    fontSize: number
    color: Vector4
    drawOrder: number
    alignX: number
    alignY: number
    wordWrap: boolean
    shrinkToFit: boolean
    shadow: boolean
    shadowColor: Vector4
    shadowOffset: Vector2
    outline: boolean
    outlineColor: Vector4
    outlineThickness: number
end
declare extern type Transform with
    read isValid: boolean
    position: Vector3
    rotation: Vector4
    scale: Vector3
    localPosition: Vector3
    localRotation: Vector4
    localScale: Vector3
    relativeHeight: number
    read sectorIndex: number
    heightMode: number
    isDirty: boolean
    read forward: Vector3
    read right: Vector3
    read up: Vector3
    @checked function AddPosition(self, position: (Vector3)): ()
    @checked function LookAt(self, point: (Vector3), yawOnly: (boolean?)): ()
    @checked function LookDirection(self, direction: (Vector3), yawOnly: (boolean?)): ()
    @checked function DistanceTo(self, target: (Entity | Vector3)): (number)
    @checked function DistanceTo2D(self, target: (Entity | Vector3)): (number)
    @checked function DirectionTo(self, target: (Entity | Vector3)): (Vector3)
    @checked function DirectionTo2D(self, target: (Entity | Vector3)): (Vector3)
end
declare extern type Sprite with
    read isValid: boolean
    offset: Vector3
    read size: Vector2
    isActive: boolean
    sideCount: number
    color: Vector4
    shadow: string
    northTextureFileName: string
    northEastTextureFileName: string
    eastTextureFileName: string
    southEastTextureFileName: string
    southTextureFileName: string
    southWestTextureFileName: string
    westTextureFileName: string
    northWestTextureFileName: string
    @checked function GetTextureFileName(self, slot: (number)): (string)
    @checked function SetTextureFileName(self, slot: (number), fileName: (string)): ()
    @checked function ClearTextureFileName(self, slot: (number)): ()
    @checked function ClearAllTextureFileNames(self): ()
end
declare extern type Entity with
    read id: number
    read isValid: boolean
    name: string
    enabled: boolean
    state: number
    shaderMask: number
    maskOnly: boolean
    read hasTransform: boolean
    read transform: Transform?
    read hasSprite: boolean
    read sprite: Sprite?
    read hasAudioSource: boolean
    read audioSource: AudioSource?
    read hasPlayerController: boolean
    read playerController: PlayerController?
    read hasCamera: boolean
    read camera: Camera?
    read hasCollider: boolean
    read collider: Collider?
    read hasRigidbody: boolean
    read rigidbody: Rigidbody?
    read hasModel: boolean
    read model: Model?
    read hasFlipbook: boolean
    read flipbook: Flipbook?
    read hasModelAnimation: boolean
    read modelAnimation: ModelAnimation?
    read hasPathfinder: boolean
    read pathfinder: Pathfinder?
    read hasMonsterAI: boolean
    read hasParticleEmitter: boolean
    read monsterAI: MonsterAI?
    read particleEmitter: ParticleEmitter?
    read hasLight: boolean
    read light: Light?
    read hasUITransform: boolean
    read uiTransform: UITransform?
    read hasUISprite: boolean
    read uiSprite: UISprite?
    read hasUIText: boolean
    read uiText: UIText?
    read hasUIButton: boolean
    read uiButton: UIButton?
    read hasUIToggle: boolean
    read uiToggle: UIToggle?
    read hasScript: boolean
    read tagCount: number
    read boxSize: Vector3
    @checked function Destroy(self): ()
    @checked function GetScript(self, name: (string)): (any)
    @checked function GetScriptById(self, instanceId: (number)): (any)
    @checked function GetScripts(self): ({any})
    @checked function HasScriptNamed(self, name: (string)): (boolean)
    @checked function HasTag(self, tag: (string)): (boolean)
    @checked function GetTag(self, index: (number)): (string)
    @checked function AddTag(self, tag: (string)): (boolean)
    @checked function RemoveTag(self, tag: (string)): (boolean)
    @checked function GetSector(self): (Sector?)
    @checked function SetParent(self, parent: (Entity?), keepWorld: (boolean?)): (boolean)
    @checked function GetParent(self): (Entity?)
    @checked function GetChildren(self): ({Entity})
    @checked function AddComponent(self, component: (number | string)): (Transform | Sprite | AudioSource | PlayerController | Camera | Collider | Rigidbody | Model | Flipbook | ModelAnimation | Pathfinder | MonsterAI | UITransform | UISprite | UIText | UIButton | UIToggle | any)
    @checked function GetComponents(self, component: (number)): ({[any]: any})
    @checked function RemoveComponent(self, component: (number | Transform | Sprite | AudioSource | PlayerController | Camera | Collider | Rigidbody | Model | Flipbook | ModelAnimation | Pathfinder | MonsterAI | UITransform | UISprite | UIText | UIButton | UIToggle)): (boolean)
end
declare extern type LevelInfo with
    read name: string
    read index: number
    read path: string
    read isCurrent: boolean
    @checked function Load(self): ()
end
declare extern type SaveGameInfo with
    read slot: string
    read title: string
    read level: string
    read time: number
    read date: string
end
declare extern type Wall with
    read id: number
    read isValid: boolean
    read start: Vector2
    ["end"]: Vector2
    read frontSector: number
    read backSector: number
    read dir: Vector2
    read normal: Vector2
    read length: number
    read isPortal: boolean
    color: Vector4
    topColor: Vector4
    bottomColor: Vector4
    middleColor: Vector4
    topSky: boolean
    bottomSky: boolean
    middleSky: boolean
    topSkyProjection: number
    bottomSkyProjection: number
    middleSkyProjection: number
    topTexture: string
    bottomTexture: string
    topTextureOffset: Vector2
    bottomTextureOffset: Vector2
    topTextureScale: Vector2
    bottomTextureScale: Vector2
    topAnchor: number
    bottomAnchor: number
    middleTexture: string
    middleTextureOffset: Vector2
    middleTextureScale: Vector2
    middleAnchor: number
    middleHasCollision: boolean
    middleIgnoredByRaycast: boolean
    upperLowerIgnoredByRaycast: boolean
    blocksPathfinders: boolean
    blocksSound: boolean
    automapSecret: boolean
    automapSeen: boolean
    read tagCount: number
    state: number
    shaderMask: number
    maskOnly: boolean
    topAnimation: number
    topPhaseOffset: number
    topScrollSpeed: Vector2
    bottomAnimation: number
    bottomPhaseOffset: number
    bottomScrollSpeed: Vector2
    middleAnimation: number
    middlePhaseOffset: number
    middleScrollSpeed: Vector2
    @checked function ClearTopTexture(self): ()
    @checked function ClearBottomTexture(self): ()
    @checked function ClearMiddleTexture(self): ()
    @checked function HasTag(self, tag: (string)): (boolean)
    @checked function GetTag(self, index: (number)): (string)
    @checked function GetTopFrames(self): ({[any]: any})
    function SetTopFrames(self, frames: ({[any]: any})): ()
    @checked function AddTopFrame(self, texture: (string), duration: (number?)): ()
    @checked function ClearTopFrames(self): ()
    @checked function RestartTopAnimation(self): ()
    @checked function GetBottomFrames(self): ({[any]: any})
    function SetBottomFrames(self, frames: ({[any]: any})): ()
    @checked function AddBottomFrame(self, texture: (string), duration: (number?)): ()
    @checked function ClearBottomFrames(self): ()
    @checked function RestartBottomAnimation(self): ()
    @checked function GetMiddleFrames(self): ({[any]: any})
    function SetMiddleFrames(self, frames: ({[any]: any})): ()
    @checked function AddMiddleFrame(self, texture: (string), duration: (number?)): ()
    @checked function ClearMiddleFrames(self): ()
    @checked function RestartMiddleAnimation(self): ()
end
declare extern type SectorFloor with
    read index: number
    read isValid: boolean
    floorHeight: number
    ceilingHeight: number
    floorColor: Vector4
    ceilingColor: Vector4
    floorSky: boolean
    ceilingSky: boolean
    floorSkyProjection: number
    ceilingSkyProjection: number
    floorTexture: string
    ceilingTexture: string
    read tagCount: number
    state: number
    shaderMask: number
    maskOnly: boolean
    floorAnimation: number
    floorPhaseOffset: number
    floorScrollSpeed: Vector2
    ceilingAnimation: number
    ceilingPhaseOffset: number
    ceilingScrollSpeed: Vector2
    @checked function ClearFloorTexture(self): ()
    @checked function ClearCeilingTexture(self): ()
    @checked function HasTag(self, tag: (string)): (boolean)
    @checked function GetTag(self, index: (number)): (string)
    @checked function GetFloorFrames(self): ({[any]: any})
    function SetFloorFrames(self, frames: ({[any]: any})): ()
    @checked function AddFloorFrame(self, texture: (string), duration: (number?)): ()
    @checked function ClearFloorFrames(self): ()
    @checked function RestartFloorAnimation(self): ()
    @checked function GetCeilingFrames(self): ({[any]: any})
    function SetCeilingFrames(self, frames: ({[any]: any})): ()
    @checked function AddCeilingFrame(self, texture: (string), duration: (number?)): ()
    @checked function ClearCeilingFrames(self): ()
    @checked function RestartCeilingAnimation(self): ()
end
declare extern type Sector with
    read id: number
    read isValid: boolean
    name: string
    floorHeight: number
    light: Vector3
    read floorCount: number
    read vertexCount: number
    read wallCount: number
    read entityCount: number
    read neighborCount: number
    read tagCount: number
    @checked function GetFloor(self, index: (number)): (SectorFloor)
    @checked function GetVertex(self, index: (number)): (Vector2)
    @checked function GetWall(self, index: (number)): (Wall)
    @checked function GetEntity(self, index: (number)): (Entity)
    @checked function GetNeighbor(self, index: (number)): (Sector)
    @checked function HasTag(self, tag: (string), floorIndex: (number?)): (boolean)
    @checked function GetFloorIndexAt(self, position: (Vector3)): (number)
    @checked function GetTag(self, index: (number)): (string)
    @checked function MoveFloorToCeiling(self, floorIndex: (number), speed: (number), gap: (number?), collision: (number?)): ()
    @checked function MoveCeilingToFloor(self, floorIndex: (number), speed: (number), gap: (number?), collision: (number?)): ()
    @checked function MoveFloorToCeilingOverTime(self, floorIndex: (number), seconds: (number), gap: (number?), collision: (number?)): ()
    @checked function MoveCeilingToFloorOverTime(self, floorIndex: (number), seconds: (number), gap: (number?), collision: (number?)): ()
    @checked function IsMoving(self, floorIndex: (number)): (boolean)
    @checked function StopMoving(self, floorIndex: (number)): ()
    @checked function ContainsEntity(self, entity: (Entity)): (boolean)
    @checked function ContainsEntityWithTag(self, tag: (string)): (boolean)
    @checked function GetEntities(self): ({Entity})
    @checked function GetEntitiesWithTag(self, tag: (string)): ({Entity})
    @checked function CountEntities(self, tag: (string?)): (number)
    @checked function IsEmpty(self): (boolean)
    @checked function MoveFloorTo(self, floorIndex: (number), height: (number), speed: (number), collision: (number?)): ()
    @checked function MoveCeilingTo(self, floorIndex: (number), height: (number), speed: (number), collision: (number?)): ()
    @checked function MoveFloorToOverTime(self, floorIndex: (number), height: (number), seconds: (number), collision: (number?)): ()
    @checked function MoveCeilingToOverTime(self, floorIndex: (number), height: (number), seconds: (number), collision: (number?)): ()
    @checked function IsFloorMoving(self, floorIndex: (number)): (boolean)
    @checked function IsCeilingMoving(self, floorIndex: (number)): (boolean)
    @checked function FadeLight(self, color: (Vector3), seconds: (number)): ()
    @checked function IsLightFading(self): (boolean)
    @checked function GetCenter(self): (Vector2)
    @checked function GetArea(self): (number)
    @checked function GetBounds(self): (Vector2, Vector2)
    @checked function DistanceToSector(self, entity: (Entity)): (number)
    @checked function DistanceToSectorSquared(self, entity: (Entity)): (number)
    @checked function RandomPointInside(self, floorIndex: (number?)): (Vector3)
    @checked function GetFloorHeightAt(self, position: (Vector2 | Vector3), floorIndex: (number?)): (number)
    @checked function GetCeilingHeightAt(self, position: (Vector2 | Vector3), floorIndex: (number?)): (number)
end
declare extern type Behaviour with
    read isValid: boolean
    read entity: Entity
    enabled: boolean
end
declare mathT: {
    read Pi: number,
    read Tau: number,
    read HalfPi: number,
    read E: number,
    read Sqrt2: number,
    read Infinity: number,
    read NegativeInfinity: number,
    read Epsilon: number,
    read MaxInteger: number,
    read MinInteger: number,
    Abs: @checked (value: (number)) -> (number),
    Sign: @checked (value: (number)) -> (number),
    Floor: @checked (value: (number)) -> (number),
    Ceil: @checked (value: (number)) -> (number),
    Round: @checked (value: (number), digits: (number)) -> (number),
    Trunc: @checked (value: (number)) -> (number),
    Frac: @checked (value: (number)) -> (number),
    Min: @checked (a: (number), b: (number)) -> (number),
    Max: @checked (a: (number), b: (number)) -> (number),
    Mod: @checked (value: (number), divisor: (number)) -> (number),
    Fmod: @checked (value: (number), divisor: (number)) -> (number),
    Sqrt: @checked (value: (number)) -> (number),
    Pow: @checked (base: (number), exponent: (number)) -> (number),
    Exp: @checked (value: (number)) -> (number),
    Log: @checked (value: (number), base: (number)) -> (number),
    Log10: @checked (value: (number)) -> (number),
    Log2: @checked (value: (number)) -> (number),
    Hypot: @checked (x: (number), y: (number)) -> (number),
    Sin: @checked (radians: (number)) -> (number),
    Cos: @checked (radians: (number)) -> (number),
    Tan: @checked (radians: (number)) -> (number),
    Asin: @checked (value: (number)) -> (number),
    Acos: @checked (value: (number)) -> (number),
    Atan: @checked (y: (number), x: (number)) -> (number),
    Atan2: @checked (y: (number), x: (number)) -> (number),
    Sinh: @checked (value: (number)) -> (number),
    Cosh: @checked (value: (number)) -> (number),
    Tanh: @checked (value: (number)) -> (number),
    DegToRad: @checked (value: (number)) -> (number),
    RadToDeg: @checked (value: (number)) -> (number),
    Clamp: @checked (value: (number), minValue: (number), maxValue: (number)) -> (number),
    Clamp01: @checked (value: (number)) -> (number),
    Lerp: @checked (a: (number), b: (number), t: (number)) -> (number),
    LerpClamped: @checked (a: (number), b: (number), t: (number)) -> (number),
    InverseLerp: @checked (a: (number), b: (number), value: (number)) -> (number),
    Remap: @checked (value: (number), inMin: (number), inMax: (number), outMin: (number), outMax: (number)) -> (number),
    SmoothStep: @checked (a: (number), b: (number), t: (number)) -> (number),
    MoveTowards: @checked (current: (number), target: (number), maxDelta: (number)) -> (number),
    SmoothDamp: @checked (current: (number), target: (number), velocity: (number), smoothTime: (number), deltaTime: (number?)) -> (number, number),
    Repeat: @checked (value: (number), length: (number)) -> (number),
    PingPong: @checked (value: (number), length: (number)) -> (number),
    Wrap: @checked (value: (number), minValue: (number), maxValue: (number)) -> (number),
    Snap: @checked (value: (number), step: (number)) -> (number),
    DeltaAngle: @checked (from: (number), to: (number)) -> (number),
    LerpAngle: @checked (a: (number), b: (number), t: (number)) -> (number),
    MoveTowardsAngle: @checked (current: (number), target: (number), maxDelta: (number)) -> (number),
    NormalizeAngle: @checked (degrees: (number)) -> (number),
    Approximately: @checked (a: (number), b: (number), epsilon: (number)) -> (boolean),
    IsNaN: @checked (value: (number)) -> (boolean),
    IsInfinite: @checked (value: (number)) -> (boolean),
    IsFinite: @checked (value: (number)) -> (boolean),
    Random: @checked (min: (number), max: (number)) -> (number),
    RandomF: @checked (min: (number), max: (number)) -> (number),
    RandomFast: @checked () -> (number),
    RandomSeed: @checked (seed: (number)) -> (),
    RandomBool: @checked () -> (boolean),
    RandomOnUnitCircle: @checked () -> (Vector2),
    RandomInsideUnitCircle: @checked () -> (Vector2),
    RandomOnUnitSphere: @checked () -> (Vector3),
    RandomInsideUnitSphere: @checked () -> (Vector3),
    Vector2Add: @checked (a: (Vector2), b: (Vector2)) -> (Vector2),
    Vector2Sub: @checked (a: (Vector2), b: (Vector2)) -> (Vector2),
    Vector2Mul: @checked (a: (Vector2), b: (Vector2)) -> (Vector2),
    Vector2Div: @checked (a: (Vector2), b: (Vector2)) -> (Vector2),
    Vector2Scale: @checked (v: (Vector2), scale: (number)) -> (Vector2),
    Vector2Negate: @checked (v: (Vector2)) -> (Vector2),
    Vector2Length: @checked (v: (Vector2)) -> (number),
    Vector2LengthSquared: @checked (v: (Vector2)) -> (number),
    Vector2Normalize: @checked (v: (Vector2)) -> (Vector2),
    Vector2Distance: @checked (a: (Vector2), b: (Vector2)) -> (number),
    Vector2DistanceSquared: @checked (a: (Vector2), b: (Vector2)) -> (number),
    Vector2Dot: @checked (a: (Vector2), b: (Vector2)) -> (number),
    Vector2Cross: @checked (a: (Vector2), b: (Vector2)) -> (number),
    Vector2Lerp: @checked (a: (Vector2), b: (Vector2), t: (number)) -> (Vector2),
    Vector2MoveTowards: @checked (current: (Vector2), target: (Vector2), maxDistance: (number)) -> (Vector2),
    Vector2Angle: @checked (from: (Vector2), to: (Vector2)) -> (number),
    Vector2SignedAngle: @checked (from: (Vector2), to: (Vector2)) -> (number),
    Vector2Rotate: @checked (v: (Vector2), degrees: (number)) -> (Vector2),
    Vector2FromAngle: @checked (degrees: (number)) -> (Vector2),
    Vector2ToAngle: @checked (v: (Vector2)) -> (number),
    Vector2Perpendicular: @checked (v: (Vector2)) -> (Vector2),
    Vector2Reflect: @checked (v: (Vector2), normal: (Vector2)) -> (Vector2),
    Vector2Project: @checked (v: (Vector2), onto: (Vector2)) -> (Vector2),
    Vector2ClampLength: @checked (v: (Vector2), maxLength: (number)) -> (Vector2),
    Vector2Min: @checked (a: (Vector2), b: (Vector2)) -> (Vector2),
    Vector2Max: @checked (a: (Vector2), b: (Vector2)) -> (Vector2),
    Vector3Add: @checked (a: (Vector3), b: (Vector3)) -> (Vector3),
    Vector3Sub: @checked (a: (Vector3), b: (Vector3)) -> (Vector3),
    Vector3Mul: @checked (a: (Vector3), b: (Vector3)) -> (Vector3),
    Vector3Div: @checked (a: (Vector3), b: (Vector3)) -> (Vector3),
    Vector3Scale: @checked (v: (Vector3), scale: (number)) -> (Vector3),
    Vector3Negate: @checked (v: (Vector3)) -> (Vector3),
    Vector3Length: @checked (v: (Vector3)) -> (number),
    Vector3LengthSquared: @checked (v: (Vector3)) -> (number),
    Vector3Normalize: @checked (v: (Vector3)) -> (Vector3),
    Vector3Distance: @checked (a: (Vector3), b: (Vector3)) -> (number),
    Vector3DistanceSquared: @checked (a: (Vector3), b: (Vector3)) -> (number),
    Vector3Dot: @checked (a: (Vector3), b: (Vector3)) -> (number),
    Vector3Cross: @checked (a: (Vector3), b: (Vector3)) -> (Vector3),
    Vector3Lerp: @checked (a: (Vector3), b: (Vector3), t: (number)) -> (Vector3),
    Vector3MoveTowards: @checked (current: (Vector3), target: (Vector3), maxDistance: (number)) -> (Vector3),
    Vector3Angle: @checked (from: (Vector3), to: (Vector3)) -> (number),
    Vector3Reflect: @checked (v: (Vector3), normal: (Vector3)) -> (Vector3),
    Vector3Project: @checked (v: (Vector3), onto: (Vector3)) -> (Vector3),
    Vector3ProjectOnPlane: @checked (v: (Vector3), planeNormal: (Vector3)) -> (Vector3),
    Vector3ClampLength: @checked (v: (Vector3), maxLength: (number)) -> (Vector3),
    Vector3Min: @checked (a: (Vector3), b: (Vector3)) -> (Vector3),
    Vector3Max: @checked (a: (Vector3), b: (Vector3)) -> (Vector3),
    Vector4Add: @checked (a: (Vector4), b: (Vector4)) -> (Vector4),
    Vector4Sub: @checked (a: (Vector4), b: (Vector4)) -> (Vector4),
    Vector4Mul: @checked (a: (Vector4), b: (Vector4)) -> (Vector4),
    Vector4Scale: @checked (v: (Vector4), scale: (number)) -> (Vector4),
    Vector4Lerp: @checked (a: (Vector4), b: (Vector4), t: (number)) -> (Vector4),
    QuaternionFromEuler: @checked (x: (number), y: (number), z: (number)) -> (Vector4),
    QuaternionToEuler: @checked (q: (Vector4)) -> (Vector3),
    QuaternionAngleAxis: @checked (axis: (Vector3), degrees: (number)) -> (Vector4),
    QuaternionMultiply: @checked (a: (Vector4), b: (Vector4)) -> (Vector4),
    QuaternionRotate: @checked (q: (Vector4), v: (Vector3)) -> (Vector3),
}
declare Vector2: @checked (x: number?, y: number?) -> Vector2
declare Vector3: @checked (x: number?, y: number?, z: number?) -> Vector3
declare Vector4: @checked (x: number?, y: number?, z: number?, w: number?) -> Vector4
declare ColliderType: {
    read Sphere: number,
    read Box: number,
    read Capsule: number,
    read Mesh: number,
}
declare PlayerView: {
    read FirstPerson: number,
    read ThirdPerson: number,
}
declare PlayerBodyFacing: {
    read Camera: number,
    read Movement: number,
}
declare PathfinderInput: {
    read Position: number,
    read Entity: number,
}
declare PathfinderFacing: {
    read MoveDirection: number,
    read Target: number,
    read None: number,
}
declare PathfinderTurning: {
    read Steps45: number,
    read Snap: number,
}
declare MonsterAIState: {
    read Idle: number,
    read Chasing: number,
    read Dead: number,
}
declare UIFillMode: {
    read None: number,
    read Horizontal: number,
    read Vertical: number,
    read Radial: number,
}
declare UIFillOrigin: {
    read Left: number,
    read Right: number,
    read Bottom: number,
    read Top: number,
}
declare UITextAlignX: {
    read Left: number,
    read Center: number,
    read Right: number,
}
declare UITextAlignY: {
    read Top: number,
    read Middle: number,
    read Bottom: number,
}
declare HeightMode: {
    read Free: number,
    read Floor: number,
    read Ceiling: number,
}
declare UI: {
    SetLayoutVisible: @checked (name: (string), visible: (boolean)) -> (),
    IsLayoutVisible: @checked (name: (string)) -> (boolean),
}
declare Component: {
    read Transform: number,
    read Sprite: number,
    read AudioSource: number,
    read PlayerController: number,
    read Camera: number,
    read Collider: number,
    read Rigidbody: number,
    read Model: number,
    read Flipbook: number,
    read ModelAnimation: number,
    read Pathfinder: number,
    read MonsterAI: number,
    read ParticleEmitter: number,
    read Light: number,
    read UITransform: number,
    read UISprite: number,
    read UIText: number,
    read UIButton: number,
    read UIToggle: number,
}
declare Key: {
    read A: number,
    read B: number,
    read C: number,
    read D: number,
    read E: number,
    read F: number,
    read G: number,
    read H: number,
    read I: number,
    read J: number,
    read K: number,
    read L: number,
    read M: number,
    read N: number,
    read O: number,
    read P: number,
    read Q: number,
    read R: number,
    read S: number,
    read T: number,
    read U: number,
    read V: number,
    read W: number,
    read X: number,
    read Y: number,
    read Z: number,
    read Alpha1: number,
    read Alpha2: number,
    read Alpha3: number,
    read Alpha4: number,
    read Alpha5: number,
    read Alpha6: number,
    read Alpha7: number,
    read Alpha8: number,
    read Alpha9: number,
    read Alpha0: number,
    read Enter: number,
    read Escape: number,
    read Backspace: number,
    read Tab: number,
    read Space: number,
    read Minus: number,
    read Equals: number,
    read LeftBracket: number,
    read RightBracket: number,
    read Backslash: number,
    read Semicolon: number,
    read Quote: number,
    read BackQuote: number,
    read Comma: number,
    read Period: number,
    read Slash: number,
    read CapsLock: number,
    read F1: number,
    read F2: number,
    read F3: number,
    read F4: number,
    read F5: number,
    read F6: number,
    read F7: number,
    read F8: number,
    read F9: number,
    read F10: number,
    read F11: number,
    read F12: number,
    read PrintScreen: number,
    read ScrollLock: number,
    read Pause: number,
    read Insert: number,
    read Home: number,
    read PageUp: number,
    read Delete: number,
    read End: number,
    read PageDown: number,
    read Right: number,
    read Left: number,
    read Down: number,
    read Up: number,
    read NumLock: number,
    read KeypadDivide: number,
    read KeypadMultiply: number,
    read KeypadMinus: number,
    read KeypadPlus: number,
    read KeypadEnter: number,
    read Keypad1: number,
    read Keypad2: number,
    read Keypad3: number,
    read Keypad4: number,
    read Keypad5: number,
    read Keypad6: number,
    read Keypad7: number,
    read Keypad8: number,
    read Keypad9: number,
    read Keypad0: number,
    read KeypadPeriod: number,
    read LCtrl: number,
    read LShift: number,
    read LAlt: number,
    read RCtrl: number,
    read RShift: number,
    read RAlt: number,
}
declare Input: {
    read MouseLeft: number,
    read MouseMiddle: number,
    read MouseRight: number,
    read MouseBack: number,
    read MouseForward: number,
    GetKeyDown: @checked (key: (number)) -> (boolean),
    GetKey: @checked (key: (number)) -> (boolean),
    GetKeyUp: @checked (key: (number)) -> (boolean),
    GetAnyKey: @checked () -> (number?),
    GetAnyKeyDown: @checked () -> (number?),
    GetAnyKeyUp: @checked () -> (number?),
    GetKeyName: @checked (key: (number)) -> (string),
    GetDoubleKeyDown: @checked (key: (number), keyTwo: (number)) -> (boolean),
    GetDoubleKey: @checked (key: (number), keyTwo: (number)) -> (boolean),
    GetMouseButtonDown: @checked (button: (number)) -> (boolean),
    GetMouseButton: @checked (button: (number)) -> (boolean),
    GetMouseButtonUp: @checked (button: (number)) -> (boolean),
    GetMousePosition: @checked () -> (Vector2),
    GetMouseDelta: @checked () -> (Vector2),
    GetMouseScroll: @checked () -> (number),
}
declare CursorLockMode: {
    read None: number,
    read Locked: number,
    read Confined: number,
}
declare Cursor: {
    lockState: number,
    visible: boolean,
}
declare Debug: {
    Print: @checked (...any) -> (),
    LogInfo: @checked (...any) -> (),
    LogError: @checked (...any) -> (),
    LogCritical: @checked (...any) -> (),
    LogWarning: @checked (...any) -> (),
}
declare Game: {
    MessageBox: {
    font: string,
    fontSize: number,
    anchor: number,
    offset: Vector2,
    align: number,
    wrapWidth: number,
    background: boolean,
    backgroundColor: Vector4,
    backgroundTexture: string,
    padding: Vector2,
    shadow: boolean,
    shadowColor: Vector4,
    shadowOffset: Vector2,
    outline: boolean,
    outlineColor: Vector4,
    outlineThickness: number,
    fadeIn: number,
    fadeOut: number,
    stack: boolean,
    maxMessages: number,
    spacing: number,
    typewriter: boolean,
    letterDelay: number,
    spaceDelay: number,
    sentencePause: number,
    commaPause: number,
    typingSound: string,
    typingSoundVolume: number,
    typingSoundInterval: number,
    typingSoundPitchVariation: number,
    Show: @checked (text: (string), template: (string?), color: (Vector3?), duration: (number?)) -> (),
    SetMessage: @checked (text: (string), color: (Vector3?), duration: (number?)) -> (),
    Clear: @checked () -> (),
    Reset: @checked () -> (),
    GetMessages: @checked () -> ({string}),
    IsTyping: @checked () -> (boolean),
    FinishTyping: @checked () -> (),
},
    Sky: {
    mode: number,
    texture: string,
    upFaceTurns: number,
    downFaceTurns: number,
    rotation: number,
    rotationSpeed: number,
    tint: Vector3,
    horizonOffset: number,
    fallbackColor: Vector3,
    SetCubemapFace: @checked (face: (number), path: (string)) -> (),
    GetCubemapFace: @checked (face: (number)) -> (string),
    Reset: @checked () -> (),
},
    read levelName: string,
    read nextLevelName: string,
    read levelIndex: number?,
    read isEditor: boolean,
    read isExported: boolean,
    LoadLevel: @checked (levelName: (string)) -> (),
    LoadNextLevel: @checked () -> (),
    Levels: @checked () -> ({LevelInfo}),
    SaveGame: @checked (slot: (string), title: (string?)) -> (),
    LoadGame: @checked (slot: (string)) -> (boolean),
    HasSaveGame: @checked (slot: (string)) -> (boolean),
    DeleteSaveGame: @checked (slot: (string)) -> (boolean),
    GetSaveGames: @checked () -> ({SaveGameInfo}),
    GetSaveGame: @checked (slot: (string)) -> (SaveGameInfo?),
    RestartLevel: @checked () -> (),
    Pause: @checked () -> (),
    Quit: @checked () -> (),
    Raycast: @checked (origin: (Vector3), direction: (Vector3), length: (number), ignoredEntityID: (number), requireCollider: (boolean), rayType: (number?), requiredTags: ({string}?), ignoredTags: ({string}?)) -> ({[any]: any}),
    Raycast2D: @checked (origin: (Vector3), direction: (Vector3), length: (number), ignoredEntityID: (number), requireCollider: (boolean), rayType: (number?), requiredTags: ({string}?), ignoredTags: ({string}?)) -> ({[any]: any}),
    EmitParticles: @checked (prefab: (Entity | string), position: (Vector3), direction: (Vector3?), scale: (number?)) -> (number),
    StainSurface: @checked (origin: (Vector3), direction: (Vector3), length: (number), texture: (string), size: (number), color: (Vector4?), lifetime: (number?), noStainTag: (string?)) -> (boolean),
    ClearStains: @checked () -> (),
    Signal: @checked (name: (string), instigator: (Entity?)) -> (),
    NoiseAlert: @checked (target: (Entity), emitter: (Entity?)) -> (),
    LineOfSight: @checked (from: (Vector3), to: (Vector3)) -> (boolean),
    CreateEntity: @checked (isUIEntityOrEntity: (boolean | Entity?), position: (Vector3?), rotation: (Vector4?)) -> (Entity?),
    FindEntity: @checked (name: (string)) -> (Entity?),
    FindEntities: @checked (name: (string)) -> ({Entity}),
    FindEntitiesWithTag: @checked (tag: (string)) -> ({Entity}),
    FindNearestWithTag: @checked (tag: (string), from: (Vector3 | Entity), maxDistance: (number?)) -> (Entity?),
    OverlapSphere: @checked (center: (Vector3), radius: (number), tag: (string?)) -> ({Entity}),
    GetEntity: @checked (id: (number)) -> (Entity?),
    GetEntities: @checked () -> ({Entity}),
    GetSectorAt: @checked (position: (Vector2 | Vector3)) -> (Sector?),
    GetVariable: @checked (name: (string)) -> (number),
    SetVariable: @checked (name: (string), value: (number)) -> (),
}
declare RayType: {
    read General: number,
    read Interact: number,
    read LineOfSight: number,
    read Bullet: number,
    read Custom: number,
}
declare MessageAnchor: {
    read TopLeft: number,
    read TopCenter: number,
    read TopRight: number,
    read MiddleLeft: number,
    read Center: number,
    read MiddleRight: number,
    read BottomLeft: number,
    read BottomCenter: number,
    read BottomRight: number,
}
declare TextAlign: {
    read Left: number,
    read Center: number,
    read Right: number,
}
declare SkyMode: {
    read Cubemap: number,
    read Equirectangular: number,
    read Cylinder: number,
}
declare SkyFace: {
    read Right: number,
    read Left: number,
    read Up: number,
    read Down: number,
    read Front: number,
    read Back: number,
}
declare Audio: {
    PlayAt: @checked (sound: (string), position: (Vector3), gain: (number?), pitch: (number?)) -> (),
    Play2D: @checked (sound: (string), gain: (number?), pitch: (number?)) -> (),
}
declare TextureAnimation: {
    read Loop: number,
    read PingPong: number,
    read Once: number,
}
declare SkyProjection: {
    read Cylinder: number,
    read Equirectangular: number,
}
declare WallAnchor: {
    read Auto: number,
    read TopEdge: number,
    read BottomEdge: number,
    read World: number,
    read SectorCeiling: number,
}
declare SectorCollision: {
    read ForceMove: number,
    read Stop: number,
    read Retract: number,
    read DontMove: number,
}
declare Saving: {
    SaveNumber: @checked (fileName: (string), name: (string), value: (number)) -> (),
    LoadNumber: @checked (fileName: (string), name: (string), default: (number?)) -> (number),
    SaveText: @checked (fileName: (string), name: (string), value: (string)) -> (),
    LoadText: @checked (fileName: (string), name: (string), default: (string?)) -> (string),
    SaveBool: @checked (fileName: (string), name: (string), value: (boolean)) -> (),
    LoadBool: @checked (fileName: (string), name: (string), default: (boolean?)) -> (boolean),
    SaveVector3: @checked (fileName: (string), name: (string), value: (Vector3)) -> (),
    LoadVector3: @checked (fileName: (string), name: (string), default: (Vector3?)) -> (Vector3),
    HasKey: @checked (fileName: (string), name: (string)) -> (boolean),
    DeleteKey: @checked (fileName: (string), name: (string)) -> (boolean),
    FileExists: @checked (fileName: (string)) -> (boolean),
    DeleteFile: @checked (fileName: (string)) -> (boolean),
    GetFiles: @checked () -> ({string}),
    ClearSavedStates: @checked () -> (),
}
declare Music: {
    Start: @checked () -> (),
    Stop: @checked () -> (),
    Pause: @checked () -> (),
    SwitchToIndex: @checked (index: (number)) -> (),
    SetVolume: @checked (volume: (number)) -> (),
}
declare Renderer: {
    SetFullbright: @checked (enabled: (boolean)) -> (),
    AddPostShader: @checked (shader: (string)) -> (),
    RemovePostShader: @checked (shader: (string)) -> (),
    SetPostShader: @checked (shader: (string)) -> (),
    ClearPostShaders: @checked () -> (),
    SetVertexShader: @checked (shader: (string | nil)) -> (),
    GetVertexShader: @checked () -> (string | nil),
    SetShaderParam: @checked (shader: (string), name: (string), value: (number | boolean | Vector2 | Vector3 | Vector4 | string)) -> (),
}
declare GameTime: {
    read deltaTime: number,
    read unscaledDeltaTime: number,
    timeScale: number,
    read time: number,
    read unscaledTime: number,
    read frameCount: number,
    read fixedDeltaTime: number,
    read osTime: number,
    read fps: number,
    read timeInSeconds: number,
}
declare entity: Entity
declare sector: Sector
declare Global: {[any]: any}
declare Invoke: (fn: ((...any) -> ...any), delay: (number), ...any) -> (number)
declare InvokeReal: (fn: ((...any) -> ...any), delay: (number), ...any) -> (number)
declare InvokeFrame: (fn: ((...any) -> ...any), frames: (number), ...any) -> (number)
declare InvokeRepeating: (fn: ((...any) -> ...any), delay: (number), interval: (number), ...any) -> (number)
declare CancelInvoke: @checked (handle: (number?)) -> ()
declare IsInvoking: @checked (handle: (number?)) -> (boolean)
declare __classbegin: (...any) -> (any, any, any, any, any, any)
declare __classend: (any) -> ()
declare __new: (...any) -> any
declare __vref: (any, any) -> any

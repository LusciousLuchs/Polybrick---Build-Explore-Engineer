# OAB Foundry – Brick Building Sandbox Game

*The original game specification as provided by the project owner, formatted as Markdown with the wording unchanged.
The survival mode is expanded in [SURVIVAL_SPEC.md](SURVIVAL_SPEC.md). The architecture that answers both is in
[ARCHITECTURE.md](ARCHITECTURE.md), and the plan for Phase 1 is in [PHASE1_PLAN.md](PHASE1_PLAN.md).*

*One later decision differs from this text: section 12 says "Target Windows and Linux support where practical". The project
owner has since decided on Windows only, with Linux players using Proton (see ARCHITECTURE.md).*

## Project Overview

I want to develop a comprehensive 3D brick-building sandbox game under my independent game development studio, OAB Foundry.

The game will use generic interlocking plastic construction bricks inspired by real-world building toys. It must not use LEGO branding, logos, copyrighted characters, proprietary assets, or licensed intellectual property. All assets, branding, interfaces, and part libraries should be independently developed.

The objective is to combine creative construction, mechanical engineering, open-world exploration, business management, survival, and multiplayer into a single cohesive game.

The game should prioritize player freedom rather than predetermined construction systems or railroaded progression.

## 1. Core Design Philosophy

- Players should be able to construct practically anything they can imagine.
- Creations should be functional rather than purely decorative.
- There should be no arbitrary restrictions on what players can build.
- Game modes should share the same underlying building and simulation systems.
- Complexity should emerge from combining simple components.
- The game should support both casual builders and experienced engineering enthusiasts.
- Systems should be modular, expandable, and data-driven.
- Performance and scalability should be considered from the beginning.
- Progression should unlock opportunities rather than artificially restrict creativity.

## 2. Brick Construction System

Develop a comprehensive construction system based on interlocking bricks.

### Standard Parts

- Standard rectangular bricks
- Thin plates
- Smooth tiles
- Sloped bricks
- Curved bricks
- Wedges
- Cylindrical bricks
- Transparent bricks
- Decorative elements
- Hinged components
- Flexible components
- Structural beams
- Connection pins
- Axles
- Ball joints
- Mechanical joints

Every part should have defined properties, including:

- Unique part ID
- Dimensions
- Connection points
- Mass
- Material
- Structural strength
- Manufacturing cost
- Collision geometry
- Available colors
- Connection compatibility

Parts should be defined through a centralized, data-driven library so that adding new parts does not require modifying the core building system.

### Connection System

Bricks should support multiple connection types:

- Stud connections
- Pin connections
- Axle connections
- Hinges
- Ball joints
- Rotational joints
- Sliding joints
- Mechanical couplings

The system should automatically detect compatible connection points and allow parts to snap together accurately.

Support connections on multiple axes, inverted construction, sideways construction, and assemblies that do not necessarily conform to a single global grid.

Prevent invalid placement and unintended geometry intersections while allowing legitimate advanced building techniques.

## 3. Construction Editor

The building editor should be intuitive, responsive, and capable of handling extremely large creations.

Required features:

- Part selection browser
- Searchable part library
- Part categories and filters
- Drag-and-drop placement
- Automatic snapping
- Manual positioning
- Rotation controls
- Mirroring
- Symmetry tools
- Multi-part selection
- Copy and paste
- Undo and redo
- Assembly grouping
- Grid controls
- Color picker
- Material selection
- Part hiding and isolation
- Transparent construction view
- Connection visualization
- Blueprint saving and loading
- Importing saved assemblies
- Bill of materials
- Construction cost calculations

Players should be able to save individual mechanisms and assemblies for reuse in future projects.

For example, a player could design an entire suspension assembly, save it as a blueprint, and incorporate it into multiple vehicles.

## 4. Physics and Structural Simulation

Constructions should exist as physical objects within the game world.

The simulation should account for:

- Mass
- Gravity
- Center of mass
- Momentum
- Friction
- Structural stress
- Connection strength
- Collisions
- Mechanical motion
- Buoyancy
- Aerodynamic behavior

Bricks should be capable of separating under excessive force, allowing structures and vehicles to break apart dynamically.

However, individual bricks should not always be simulated as independent rigid bodies.

Use an optimized assembly-based physics system that treats rigidly connected bricks as consolidated physics objects whenever possible.

When connections fail, separate the affected sections into new physical assemblies.

The system should support:

- Dynamic assembly merging
- Dynamic assembly splitting
- Compound collision geometry
- Sleeping physics objects
- Spatial partitioning
- Connection graph analysis
- Distance-based simulation fidelity
- Efficient destruction simulation

The long-term objective is to support creations containing tens of thousands of bricks without unacceptable performance degradation.

## 5. Mechanical Engineering

Players should be able to construct functional machinery using mechanical components.

### Mechanical Components

- Gears
- Bevel gears
- Worm gears
- Gear racks
- Axles
- Universal joints
- Differentials
- Bearings
- Pulleys
- Belts
- Chains
- Springs
- Shock absorbers
- Clutches
- Flywheels
- Hinges
- Linear actuators
- Hydraulic components
- Pneumatic components

These components should interact through a simulated mechanical system.

Players should be able to create:

- Gearboxes
- Steering systems
- Suspension systems
- Mechanical transmissions
- Cranes
- Elevators
- Conveyor belts
- Robotic arms
- Industrial machinery
- Automated factories
- Drawbridges
- Mechanical clocks

Mechanical systems should have meaningful properties such as speed, torque, friction, mechanical efficiency, and load capacity.

Provide optional visualization tools for inspecting mechanical systems and diagnosing problems.

## 6. Electrical and Automation Systems

Introduce an electrical simulation system that allows players to power and automate their creations.

Components should include:

- Batteries
- Electric motors
- Generators
- Solar panels
- Switches
- Buttons
- Relays
- Lights
- Sensors
- Controllers
- Logic gates
- Timers
- Speakers
- Displays

Players should be able to connect electrical components through an intuitive wiring interface.

Support both simple electrical circuits and advanced programmable systems.

Potential automation features:

- Visual node-based programming
- Conditional logic
- Variable storage
- Sensor inputs
- Motor outputs
- Automated sequences
- Remote control
- User-defined control systems

Players should be able to create automated vehicles, factories, elevators, lighting systems, and other machines.

Programming should be optional rather than mandatory for basic construction.

## 7. Vehicles

Vehicles should not be limited to predetermined chassis or templates.

Players should be able to construct vehicles from scratch using the same components available for general construction.

Supported vehicle categories should include:

- Cars
- Trucks
- Motorcycles
- Trains
- Construction equipment
- Agricultural machinery
- Boats
- Ships
- Aircraft
- Helicopters
- Robotic walkers
- Custom experimental vehicles

The game should determine vehicle behavior based on the actual construction.

Vehicle performance should depend on:

- Weight
- Weight distribution
- Power
- Transmission
- Suspension
- Wheel placement
- Steering geometry
- Aerodynamic properties
- Buoyancy
- Structural integrity

Provide configurable control mapping so that players can assign inputs to motors, steering mechanisms, actuators, and other components.

Support keyboard, mouse, gamepad, and potentially steering wheel peripherals.

## 8. Game Modes

### Creative Sandbox

Creative mode should give players complete freedom.

- Unlimited construction parts
- Unlimited resources
- All technologies unlocked
- Optional gravity
- Optional destruction
- Optional environmental hazards
- Configurable physics settings
- Large construction areas
- Instant blueprint spawning
- Unlimited experimentation

This mode should function as a complete virtual brick-building experience.

### Open World / Free Roam

Players should be able to explore a large interactive world using their creations.

Potential environments include:

- Cities
- Industrial areas
- Rural communities
- Mountain regions
- Deserts
- Forests
- Oceans
- Airports
- Rail networks
- Construction sites

Players should be able to construct buildings, establish bases, operate vehicles, and interact with environmental systems.

Include optional NPCs, traffic, weather, and day/night cycles.

The world should provide meaningful opportunities to use player-built machines.

### Career Mode

Players establish and operate their own construction and engineering company.

Start with limited funds, equipment, workspace, and inventory.

Players should be able to:

- Accept customer contracts
- Design products
- Manufacture constructions
- Sell completed products
- Purchase materials
- Expand facilities
- Hire employees
- Purchase manufacturing machinery
- Automate production
- Research new materials and technologies
- Establish their own product catalog
- Manage operating expenses
- Develop a company reputation

Contracts could include:

- Designing affordable vehicles
- Constructing houses
- Manufacturing industrial equipment
- Developing transportation infrastructure
- Building agricultural machinery
- Producing custom decorative models
- Designing automated production systems

Customers should evaluate products based on cost, functionality, reliability, efficiency, and whether the requested specifications are met.

Progression should primarily occur through financial growth, manufacturing capacity, and business expansion rather than arbitrary player levels.

Players should not be forced to follow a linear technology tree.

### Survival Mode

Players begin with limited supplies in an open environment.

They must collect resources, process materials, and manufacture construction parts.

Resource systems could include:

- Raw material extraction
- Material processing
- Recycling
- Electricity generation
- Fuel production
- Part manufacturing
- Inventory management
- Transportation logistics

Players should be able to establish settlements, construct shelters, build machinery, and automate resource collection.

Environmental challenges could include:

- Severe weather
- Temperature
- Flooding
- Resource scarcity
- Power shortages
- Mechanical failures

Survival should emphasize engineering, infrastructure, and problem-solving rather than repetitive resource grinding.

### Multiplayer

Multiplayer should allow players to build and interact within shared worlds.

Potential features:

- Cooperative building
- Dedicated servers
- Private servers
- Shared creative worlds
- Cooperative survival
- Cooperative businesses
- Vehicle racing
- Engineering competitions
- Construction challenges
- Blueprint trading
- Community-created maps

Server administrators should have configurable permissions, construction limits, physics settings, and moderation tools.

The architecture should anticipate multiplayer early, even if multiplayer itself is implemented later.

## 9. Manufacturing and Economy

The manufacturing system should connect directly with Career and Survival modes.

Players should be able to transform raw materials into construction components.

Potential machinery:

- Material processors
- Plastic molding machines
- Extrusion machines
- Recycling equipment
- Assembly machines
- Automated sorting systems
- Conveyor systems
- Storage facilities

Manufacturing should account for:

- Raw material requirements
- Production time
- Energy consumption
- Operating costs
- Machine capacity
- Inventory
- Product quality

Players should be able to gradually transition from manual construction to automated manufacturing operations.

Automation should free players to focus on designing and experimenting rather than performing repetitive tasks.

## 10. Blueprint and Community Systems

Every creation should be saveable as a reusable blueprint.

Blueprints should contain:

- Part IDs
- Part positions
- Part rotations
- Colors
- Materials
- Connection information
- Mechanical configuration
- Electrical configuration
- Programming logic
- Control mappings
- Metadata
- Version information

Players should be able to share creations through an eventual community platform.

Blueprint categories could include:

- Vehicles
- Buildings
- Machinery
- Decorative models
- Mechanical assemblies
- Electrical systems
- Entire factories

Use a versioned file format with compatibility handling so that game updates do not unnecessarily invalidate older creations.

## 11. Visual Direction

The game should have its own distinct visual identity.

Aim for:

- Clean, colorful plastic construction components
- Physically based materials
- Adjustable plastic roughness
- Glossy and matte finishes
- Transparent materials
- Metallic materials
- Rubber components
- Detailed but optimized geometry
- Satisfying brick placement animations
- Distinctive placement and connection sounds

The environment should visually complement the brick constructions.

Avoid copying the visual identity, branding, characters, packaging, interfaces, or promotional materials of existing construction toy companies.

The game should feel like a premium engineering sandbox rather than an imitation of a licensed children’s game.

## 12. Technical Architecture

Design the project around modular, independent subsystems.

Suggested modules:

- Brick Definition Database
- Connection System
- Construction Editor
- Assembly Manager
- Physics Manager
- Structural Simulation
- Mechanical Simulation
- Electrical Simulation
- Logic and Automation System
- Vehicle Controller
- Blueprint Manager
- World Manager
- Inventory System
- Manufacturing System
- Economy System
- Contract System
- Game Mode Manager
- Multiplayer Replication
- Save System
- Modding API
- User Interface

Avoid monolithic scripts and tightly coupled systems.

Use event-driven architecture where appropriate.

Prioritize:

- Efficient memory management
- GPU instancing
- Mesh batching
- Frustum culling
- Occlusion culling
- Level-of-detail systems
- Multithreading where supported
- Efficient physics queries
- Deterministic construction data
- Serialization performance
- Large-world support

Maintain a clear separation between editable construction data, rendered geometry, and simulated physics objects.

Target Windows and Linux support where practical.

## 13. Modding Support

The game should eventually support community-created content.

Potential modding capabilities:

- Custom brick definitions
- Custom meshes
- Custom materials
- Custom mechanical components
- Custom maps
- Custom contracts
- Custom game modes
- Custom manufacturing machines
- Custom user interface extensions

Design the internal data structures to accommodate future modding without requiring major architectural changes.

## 14. Development Roadmap

### Phase 1 – Construction Foundation

- Basic 3D environment
- Camera controls
- Brick definitions
- Part browser
- Brick placement
- Connection detection
- Rotation
- Deletion
- Selection
- Undo and redo
- Blueprint saving and loading

### Phase 2 – Physical Construction

- Assembly-based rigid body simulation
- Collision generation
- Structural connections
- Dynamic separation
- Mass calculation
- Center of mass
- Basic destruction

### Phase 3 – Functional Engineering

- Mechanical joints
- Motors
- Gears
- Steering
- Suspension
- Vehicle controls
- Electrical systems

### Phase 4 – World Integration

- Open-world environment
- Player movement
- Entering and controlling vehicles
- Construction outside the editor
- Environmental systems
- Persistent world saving

### Phase 5 – Career and Manufacturing

- Currency
- Inventory
- Contracts
- Manufacturing
- Business management
- Research
- Automation

### Phase 6 – Survival

- Resource collection
- Resource processing
- Infrastructure
- Environmental challenges
- Survival progression

### Phase 7 – Multiplayer and Community

- Network synchronization
- Dedicated servers
- Cooperative construction
- Community blueprint sharing
- Modding support

## 15. Instructions for Claude

Act as a senior game developer, software architect, physics programmer, and technical game designer.

Help me develop this project incrementally.

Do not attempt to implement the entire game in a single response or generate a massive, unmaintainable codebase.

Instead:

1. Evaluate the project requirements.
2. Recommend an appropriate engine and programming language if none have been selected.
3. Identify major technical challenges and architectural dependencies.
4. Propose a scalable project structure.
5. Define the fundamental brick and connection data structures.
6. Design the construction and assembly systems.
7. Establish an achievable minimum viable product.
8. Implement features incrementally.
9. Provide complete, maintainable code when implementing individual features.
10. Include testing procedures and explain how to verify each feature.
11. Identify performance bottlenecks before they become architectural problems.
12. Avoid replacing functional implementations with temporary placeholders without explicitly explaining why.
13. Preserve existing working functionality when adding new features.
14. Do not introduce unnecessary dependencies or complexity.
15. Clearly distinguish implemented functionality from planned functionality.

Do not simplify the overall vision into a basic brick placement demonstration. The initial prototype may be small, but its architecture must accommodate the full game described above.

The immediate objective is to establish a reliable, expandable brick construction system that can eventually support everything else.

Begin by proposing the technical architecture, recommended technology stack, project directory structure, and a detailed implementation plan for Phase 1.

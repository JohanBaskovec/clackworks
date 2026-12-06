# Clackworks — Design Document

*Named after the clack of relays: the sound of the first machines thinking, at the start of a road that ends in silicon.*

A 2D game for fun and for learning about how computers work, played through computing history — and an incremental game about running a computing business. You start in the 1930s alone at a desk, doing customers' calculations by hand with pen and paper for a few cents each. You save up for a used typewriter, hire human computers, and finally buy your first relays, switches and lamps to build logic, then arithmetic, then a machine that follows a program punched on paper tape and does the work faster than any person. Earnings and contracts unlock the next era's parts: vacuum tubes and magnetic core memory, then transistors and integrated circuits, then CMOS, video monitors and keyboards. Along the way you design your own instruction set, program your machines by hand in raw machine code, write drivers for real-world devices, and eventually **write your own tools — a monitor program, then an assembler — that run on your own computer**, the way early computers were bootstrapped.

An AI agent (Claude) can connect to the game and play it through a text protocol and an MCP server.

---

## 1. Goals and principles

- **Audience: programmers and engineering students.** Players are assumed to know Boolean logic, binary numbers and basic programming. Briefs don't explain what AND means or why bits matter; they explain the hardware and the history: what a relay contact or a triode actually does, how memory can be made from *this* technology, how people of the time approached a problem.
- **Full freedom.** The player designs everything from the era's basic parts upward, including the instruction set architecture (ISA). Nothing above the basic parts is imposed by the game. The only native parts are basic components (relays, tubes, diodes, transistors…), things that bridge to the real world (power, clock, I/O devices), and one explicit convenience: scaled copies of the player's own memory designs (§7).
- **Only parts, wires and devices.** The game is a circuit simulator with I/O devices the player writes drivers for. It has no assembler, compiler, loader or debugger, and knows nothing about the player's ISA. All software is entered as raw machine code through circuits the player builds, or produced by tools the player writes for their own computer (§9). Tools that help with *circuits* (timing analysis, waveform viewer, test benches) are allowed.
- **History as progression.** The main mode is a **career**: an incremental game where you sell calculations, and better machines earn more (§2.5). It moves through eras, each with the parts, memory technologies and devices of its time (§2). Older parts remain usable forever. An era mode lets you build freely in any era.
- **Building beats waiting.** Unlike most incremental games, the big jumps come from designing a better machine, not from waiting. Your current machine earns while you design the next one.
- **Learning is free.** Designing and simulating on the drawing board never costs money; only building the real machine that takes paid work does.
- **Teach ideas, never solutions.** Milestone briefs explain the concepts a goal needs (binary numbers, carries, feedback, timing) and device datasheets explain the hardware, but the game never shows a schematic or a solution (§2.2). Reference designs exist in the repository for testing (§3), but the game only loads them in a debug mode.
- **Physically grounded.** Timing comes from simple physical models: relay mechanics, drive strength, load capacitance, wire length. Contact bounce, glitches, races, short circuits and slow clock wires behave the way they do in real hardware.
- **Fast enough to play on.** A player-built 8-bit CPU should drive a small display interactively. This is achieved by automatically compiling the player's circuits to faster representations (§6), never by substituting hand-written models of "what the chip should do".
- **Text all the way down.** Every file is human-readable, git-friendly text (the exceptions are save states, §10.3, and contents that can't be imported from text: ROM cells and paper tapes, §7.2 and §8.2). Everything you can do in the UI can also be done through the headless protocol.
- **Deterministic.** The same circuit, inputs and input timing always produce the same results (randomness such as contact bounce comes from a seeded generator). This is needed for tests, replays and AI play. All simulation and timing arithmetic is integer or fixed-point (no floating point in the simulation), so results are bit-identical on every platform and compiler.
- **Portable.** C17 + SDL3 + CMake. Windows, macOS, Linux; web (Emscripten) later.
- **Open source under the MIT licence.** Every bundled library and font must have an MIT-compatible licence (SDL3: zlib; cJSON, miniz, microui: MIT; stb and Nuklear: public domain / MIT; fonts: SIL Open Font License).
- **Accessible and translatable** (§13.5).

### Non-goals (for now)
- Analog / SPICE-accurate simulation.
- Multiplayer.
- Strict historical accuracy where it would hurt play (e.g. all transistors use one switch model, §5.1).
- Reproducing historical or commercial machines (although a player is free to try).

---

## 2. Eras and progression

### 2.1 The eras

| Era | Flavour | New parts | New memory technology | New devices | Typical switching time |
|---|---|---|---|---|---|
| **0. Human computers** *(career only)* | 1930s | — (pen and paper, then people) | paper | used typewriter, mechanical desk calculator, staff (§2.5) | a person: seconds to minutes per operation |
| **1. Electromechanical** | late 1930s–1940s | `RELAY`, `RESISTOR`, rails, `CLOCK` (motor pulse generator) | relays themselves | `SWITCH`, `BUTTON`, `TOGGLEBANK`, `LAMP`, `LAMPBAR`, `TELEPRINTER`, `KEYPERFORATOR`, `TAPEREADER` (stepping), `TAPEPUNCH` | 5–10 ms |
| **2. Vacuum tube** | late 1940s–1950s | `TRIODE`, `DIODE` | `DELAYLINE`, `CORE`; diode-matrix ROM | `NIXIE`, `PHOTOREADER` | ~1 µs |
| **3. Transistor** | late 1950s | `NMOS` (discrete) | transistor RAM, transistor-matrix ROM | — | 50–100 ns |
| **4. Integrated circuit** | 1960s | **integrated chips** (§5.5) | — | `TELETYPE` (ASCII, with tape reader, punch and local mode) | ~20 ns |
| **5. Microprocessor** | 1970s | `PMOS` (CMOS), `CAP`, `FUSE` | DRAM (§7.3), fuse PROM (§7.2) | `LED`, `LEDBAR`, `SEG7`, `SERIALTERM`, `ASCIIKEYBOARD`, `MONITOR` (LO, MED modes) | ~5 ns |
| **6. Personal computer** | 1980s | finer integration process | — | `MONITOR` HI mode, `PS2KEYBOARD`, `SPEAKER`, `SPIFLASH` *(later)* | ~1 ns |

The table is the design intent; exact contents live in data files (§2.4) so they can be tuned without code changes.

Integrated chips get an era of their own (rather than sharing era 3 with discrete transistors) because they change how you build — laying out a die is the biggest shift in play after moving from relays to tubes — and because they arrived about a decade after the first transistor computers.

### 2.2 Unlocking
- Each era has **milestones**. In the career they are paid, in one of two forms (§2.5): **grants** for the stepping stones (showing that a component works) and **contracts** from customers for the big ones (a machine that does a job); in era mode they are optional challenges. Completing an era's required milestones — plus, in the career, buying the next era's first parts — unlocks the next era. Optional milestones exist for players who want more.
- A milestone is checked in one of two ways:
  - **Test bench milestone:** the player submits one of their chips; the game runs a test bench (§10.2) against it, e.g. "a full adder", "a 4-bit counter running at ≥ 10 kHz".
  - **Device milestone:** the game observes a device on the player's board, e.g. "the teleprinter prints `2+2=4`", "the monitor shows a stable checkerboard".
- **Era-legality:** a submission may only use parts unlocked so far. Old parts are always legal (relays lived on next to tubes historically).
- Each milestone has a **brief**: the goal, the concept behind it explained in plain words (what binary numbers are, what a carry is, why memory needs feedback, what a clock is for), and how people of the time approached it. Briefs never contain schematics or solutions. Optional **hints** can be revealed one at a time; they nudge ("what happens if you put two contacts in series?") but never give a full answer.
- Each milestone and era unlock comes with a **short historical note** (a few sentences, e.g. "1949: EDSAC runs its first program and prints a table of squares"). These are part of the data files and must be fact-checked (candidate notes: Appendix, §17). Earlier history that isn't playable (mechanical calculators, Babbage and Lovelace, Hollerith's punched cards, analog computers, Turing's 1936 paper) appears in an opening prologue and in era 1's notes.

### 2.3 Example milestones (draft)

- **Era 0 (career):** answer your first letters by hand; buy a typewriter; hire your first human computer; organise double computation (two people compute independently and compare, as real computing teams did) to stop errors; save up for your first relays.
- **Era 1:** relay AND / OR / NOT; a self-holding relay (memory); half adder, full adder (historical note: George Stibitz's 1937 "Model K", built on his kitchen table); **a 4-bit adder with toggle switches and lamps — the first machine that earns money**, run by an operator (§2.5); a counter driven by the pulse generator; a register that loads a value and keeps it; a controller that reads one tape row and acts on it; an accumulator that adds or subtracts as the tape tells it; printing a digit on the teleprinter; **a calculator controlled by punched tape** — reads instructions from tape (program not stored in memory, like the earliest machines) and prints a result on the teleprinter. → unlocks era 2.
- **Era 2:** triode inverter; diode AND/OR; a tube flip-flop and a binary counter at ≥ 10 kHz; an ALU with selectable operations; a delay-line memory that keeps 32 words circulating; a 16-word core memory plane with read-and-restore; a program counter that steps through memory; an instruction decoder that turns an opcode into control signals; a sequencer that runs fetch and execute phases; a bootstrap in a diode-matrix ROM that loads a program from tape; **a stored-program computer that prints a table of squares**. → unlocks era 3.
- **Era 3:** transistor NOR gate; a 16-word transistor RAM, verified and scaled (§7.1); a front-panel computer with deposit, examine and single-step; **a program on it that sorts a list in memory**. → unlocks era 4.
- **Era 4:** integrate a chip (a gate, then a register on one die); an integrated ALU that beats your discrete one on speed; print a message on the teletype; a minicomputer built from your integrated chips; **a bootstrap loader toggled in by hand that reads a program from paper tape through the teletype**; punch a program back to tape. → unlocks era 5.
- **Era 5:** CMOS inverter and NAND; DRAM with refresh that keeps data for 10 s; a single-chip integrated CPU; program a fuse PROM with your own circuit (§7.2); first light on the monitor (stable sync + test pattern); **a monitor program in PROM**, used from the CRT terminal or keyboard + monitor. → unlocks era 6.
- **Era 6:** text-mode video with your own font in ROM; PS/2 keyboard driver; **your own assembler running on your machine**; optional: self-hosting assembler.

Milestones within an era form a **ladder**: each needs the ideas of the previous ones plus one new idea. The jump to a stored-program computer is the steepest part of the game, so it is split into small steps (ALU, program counter, decoder, sequencer), each with its own brief. Milestones describe what a circuit must *do*, never how, and never impose an ISA. In the career, most rungs of the ladder are **grants** and the era-ending milestones are **contracts** (§2.5). Exact ladders are tuned by playtesting.

### 2.4 Modes and data
- **Career mode (main):** the incremental business game of §2.5, from pen and paper (era 0) to personal computers. A career project records its era, money, staff, machines and completed contracts.
- **Era mode:** choose an era (1–6, or "all eras" for a full sandbox) and build freely with that era's parts and everything older. No money; the era's milestones are available as optional challenges. A career project can be copied into era mode at any time.
- **Moddable by design:** eras, parts' sizes and prices, jobs, contracts, briefs and notes are plain text data, so players can make their own; the formats are documented in `docs/`.
- Era definitions are text files in the game data: `data/eras/*.era` (parts, devices, monitor modes, process constants, realism defaults, part prices, milestones with briefs and hints, historical notes), `data/milestones/*.test`, and `data/jobs/*.job` (job types for the career).

### 2.5 Career mode — a computing business

An incremental game layered on top of the simulator. Money comes from doing customers' calculations; faster and more reliable ways of computing earn more, which pays for better ways of computing.

**The opening (era 0):**
1. **By hand.** You sit alone at a desk (seen from above, at real scale, like everything else). Orders are **a physical stack of papers** on the desk, one calculation per page; new pages land on the stack as customers send work.
   - **Click the stack to start working:** the top page comes up in front of you. You work it out — in your head or on the scratch pad — and **write the answer on that same page**, below the question, with the mouse (or trackpad, or touchscreen), one digit per box (see *Handwritten answers* below). Click **OK** and the page goes to the outbox tray; the money appears.
   - **Click away** from the page at any time: it goes back on top of the stack, with whatever you had written, and you can do anything else in the game (shop, hire, build) and come back later.
   - Wrong answers aren't paid.
   - **There is always work.** A few orders are always waiting on the stack: when it runs low, new pages arrive within a second or two, so the player (and later the staff) never sits idle. The point is the feeling that people out there keep ordering computation.
   - **The first orders are trivial:** `1+1`, `5+2`, `3+4`… They get harder step by step: two-digit sums, subtraction, times tables, columns of figures to add up, multi-digit multiplication, long division, decimals, then small tables (the same calculation for many values). Pay grows with difficulty, and by the time the orders are tedious, a typewriter and an assistant look very attractive — which is the point.
2. **A used typewriter.** From now on you can **type answers on your real keyboard** instead of drawing them, with the typewriter clacking on screen. Faster, and typed answers look professional, so better-paying customers start writing.
3. **A mechanical desk calculator** (optional upgrade): a clickable adding machine on your desk that makes your own arithmetic faster — the tool real human computers used.
4. **Hiring human computers.** Staff are visible people in your office (drawn top-down, like everything else). A new hire gets a desk; they **walk to the same stack of papers, take a few pages, walk back to their desk and work through them**, pencil moving, with a floating **"+$…"** over their head for each finished page, then drop the pages in the outbox and go back for more. Orders never dry up (if someone is waiting at the stack, customers send work they can do). Staff are paid wages; this is the first income that keeps coming while you do other things. **The office keeps running while you design:** staff (and later commissioned machines) keep working and earning in the background while you are on the drawing board, so your workers literally pay for the machine you are designing. They make occasional mistakes; assigning two people to compute independently and compare (double computation, as real computing teams did) fixes that at twice the cost. A supervisor improves throughput.
5. **Your first components.** Once you can afford relays, switches and lamps, era 1 begins: build a machine that does jobs faster than people. The first paying machine can be simple — a relay adder with toggle switches and lamps, run by an operator (see staff roles below) — so money comes in long before a tape-controlled machine exists.

**Pacing of the opening:** the manual part — answering by hand, then typing — should take **at most about 10 minutes**: a little tedious on purpose, so automating feels great, but quick. Pay per page is tuned so the first human computer is affordable after about fifteen basic calculations (small sums, small multiplications and divisions) and the typewriter soon after; after that, staff do the paperwork and the player's attention moves to hiring, organising and saving up for components. Amounts shown ("+$1" and so on) are chosen so the numbers never feel painfully slow.

**Handwritten answers:**
- **Answer forms have one box per digit**, like old paper forms; this makes splitting a number into digits trivial.
- **Recognition** uses a template-matching gesture recognizer of the **$P** family (point-cloud matching of strokes): about a hundred lines of C, no machine learning, no training data, microseconds per digit. It recognises digits `0`–`9` and the few symbols answers need (`.`, `−`).
- **Calibration as onboarding:** on the first day, your new business hands you a **practice sheet** to write each symbol a few times. These become your personal templates (stored in the user data folder), which makes recognition reliable for your handwriting. More samples can be added at any time.
- **What was read is shown** in small print under each box before sending, so a misread digit can be fixed instead of costing a customer.
- **Accessibility option:** typing instead of drawing from the start (off by default, since typing is normally the typewriter's reward). Typed answers still appear in handwriting before the typewriter is bought.
- Through the protocol, answers are submitted as text (`career.job.answer`).

**Jobs:**
- Each job type (from the game data; `data/career/career.txt` in M3b) has an input, an expected output, pay, a deadline and an accuracy requirement. The game computes reference answers itself.
- Job types follow history and grow with the eras: arithmetic and sums, mathematical tables, ballistics tables, census tallies, payroll, weather calculations, airline bookings…
- **Inputs and outputs use the era's devices:** a letter (era 0), then a punched tape arriving for your reader and an answer expected on your teleprinter, later tapes for the teletype, a serial line, and so on. A machine can only take jobs whose formats it has drivers for — so writing drivers pays.
- **Contracts** are special, larger jobs that act as the era milestones ("print a table of squares for the university"), with briefs and historical notes (§2.2).

**Grants:** research money for building a component **for the first time**. Historically, much early computing was paid for this way (government research funding, university projects).
- A grant pays once, the first time the player shows a working component: a half adder, a self-holding relay, a counter, a delay-line memory… Grants are the stepping-stone milestones of the ladder (§2.3); contracts are the big ones.
- **Proof is the milestone's test bench** (§10.2), run on the **drawing board**: no parts need to be bought, so learning stays free (§1) and the grant is the reward for learning. Era-legality applies. The bench drives the board as a person would: an input named `A` is the board's switch (or button) named `A`, flipped on for 1 and off for 0, and an output named `Y` is its lamp named `Y`, 1 while lit; a chip with pins of those names works too. Briefs name the switches and lamps to use, and the player names parts on the board to match.
- **Only chips designed in this career count**, not chips brought in from the personal library.
- **They guide without giving answers:** the list of open grants shows what to build next, never how. Each grant has the milestone's brief, hints and historical note.
- **Size:** roughly the cost of the parts for the next step, so a grant pays for the next build while staff income keeps mattering.
- **Optional efficiency bonuses**, e.g. extra money for a full adder with at most N relays, or a counter faster than some rate. The target hints at how small or fast a design can be, never at a schematic. Players can ignore them.
- Grant givers are fictional organisations in the style of the period (a university fund, a defence research committee); the real history goes in the notes.

**Staff roles and how jobs reach machines (eras 1–4):** orders stay on paper for the first eras, so machines need people around them, as real computer installations did. There are no "programmer" staff: programming is the player's job.
- **Operators run front-panel machines:** following the machine's coding sheet, they set a job's operands on toggle switches, press a button, wait, and read the answer off the lamps onto the order page. This is how a simple relay adder earns money.
- **Keypunch staff** take pages from the stack and punch each job onto tape with a `KEYPERFORATOR` (later a `TELETYPE` in local mode), at human speed.
- **Operators** carry tapes to your machine's reader, start it, and change tapes.
- **Clerks** take the teleprinter printout (or punched output tape), read the answers back onto the order pages, and put them in the outbox.
- **Coding sheets** tell operators and keypunch staff how to encode a job and clerks how to read the answer — the way real programmers handed coding sheets to keypunch operators. A sheet is a short text document the player types in the game (`sheets/*.sheet`) in a **small formal language** that staff (that is, the game) follow mechanically: which fields a job has, in what order, how each is encoded (binary or decimal, bit order, number of rows or switches, ITA2 or ASCII text), how to start the machine, and where to read the answer (teleprinter text, tape rows, lamps). The language will be specified in `docs/sheet-format.md`; a first sketch:
  ```
  sheet ADD4
    input  a   : switches S0..S3, binary, lsb first
    input  b   : switches S4..S7, binary, lsb first
    start      : press GO, wait 1s
    output sum : lamps L0..L4, binary, lsb first
  end
  ```
  **What M3b implements** (`core/sheet.c`): front-panel machines only. `input NAME : switches LIST` (one per operand, in order) and one `output NAME : lamps LIST`, where LIST is device names separated by spaces or a range `S0..S7` (a prefix and numbers, either way round), followed by `binary` (the only encoding so far) and `lsb first` (the default: the first device holds bit 0) or `msb first`; and an optional `start : STEP, STEP...` with `press NAME` (a push button, held 200 ms or `press NAME for 500ms`) and `wait TIME`. Devices are the top chip's parts by instance name; commissioning checks they exist and are of the right kind, and that the switches and lamps are enough for the job's numbers. `#` starts a comment.
  The **default sheet** is plain decimal text in the era's code (ITA2, later ASCII), so a machine that reads decimal works without writing one. Sheets describe a format; they never contain programs or data, and staff punch at human speed, so they are not a loader.
- Throughput is the slowest link: a fast machine with too few operators or keypunch staff sits idle, and the office screen shows where the queue builds up.
- **Commissioning** uses the machine's coding sheet to prepare the sample jobs and to read the results.
- From era 5, jobs increasingly arrive electronically (serial line, later keyboard input from customers' terminals), and the paper workflow fades out.

**Premises:** everything is at real scale, so space matters. You start at one desk in a rented room; bigger premises (an office, a floor with a machine room, a building) are bought or rented as you grow, with **rent** as a running cost. A relay machine fills a room; an era-6 computer fits on a desk again.

**The drawing board and the office (two layers):**
- The **drawing board** is electrical: designs, simulated part by part. Each machine design is its own **board** (a top-level chip) and includes its own devices (tape reader, teleprinter, switches and lamps…), so all of a machine's wiring is inside its design. A project can hold several machine designs.
- The **office** is not electrical: the premises at real scale, with furniture, desks, staff, and **built machines** placed as footprints (their board's physical size). Machines in the office don't connect to each other (serial lines between machines may come later), so nothing needs to be simulated across them. Arranging the office is a layout task, saved in `office.layout`.
- Earnings come from commissioning measurements (below), not from live simulation. As a cosmetic touch, a built machine that is on screen actually runs its snapshot on a sample job, so its relays clack and its lamps blink (cheap for relay and tube machines; skipped when too slow to look good).

**Calendar:** the career shows a date that advances with your progress (from the 1930s to the late 1980s), so era unlocks and historical notes arrive around the right years. The date is flavour: it follows your progress and never forces it.

**Time:**
- The office runs on **one clock: the wall clock while the game is running** (stopped while the game is paused). Staff walk, work and earn on it.
- **Sim time maps 1:1 to it for earnings:** a job that commissioning measured at 20 s of sim time earns as if the machine took 20 s. A design whose simulation runs slower than real time just takes longer to commission.
- **Human speeds are tuned for fun, not realism:** a human computer might take 30–60 s per page, not 20 minutes.
- **Jobs grow instead of multiplying.** From a person to an era-6 CPU, speed grows by a factor of about 10⁸, so pay can't scale with speed. Each era brings bigger jobs (a single sum → a table of 1,000 values → a census, a payroll), and throughput is capped by the slowest link, the paper workflow. A faster machine wins bigger contracts, not millions more small ones — as the market for computation grew historically.
- The drawing board's sim time is separate: pausing or stepping a design doesn't affect the office.
- This is a first proposal. What matters is that it's fun; the numbers are settled by playtesting (§16).

**Machines and earnings:**
- **Drawing board vs production.** Designing and simulating is free and unlimited. Building a machine for paid work requires **buying its parts** (prices per era from the data files; parts get dramatically cheaper over the eras — Moore's law as economics). Parts can be sold back second-hand.
- **Built machines are frozen snapshots** of their design at the moment they were built. The design stays free to change: the built machine keeps running the old version while you work on the next one. **Upgrading** a built machine to a newer version of its design costs only the parts the new version adds (parts it no longer needs can be sold back second-hand) and requires commissioning again. **Copying** a built machine — building a second one — costs the full price of its parts.
- **Commissioning:** before a machine takes paid work, the game feeds it sample jobs through its devices and measures time per job and accuracy (in simulation, at full accuracy). Earnings are then computed from those measurements while you keep working, instead of simulating every job forever. Changing the machine requires commissioning again.
- **Running costs:** power (relay coils, tube heaters), operators' wages, and maintenance (burnt-out tubes, if that realism option is on).
- **No reputation system.** Orders keep coming whatever happens; a wrong answer simply isn't paid. (Decided after the first playtest: it made the game harder without making it more fun.)
- **Staff evolve:** as machines take over, human computers can be retrained as **operators** (running front panels, feeding tapes), keypunch staff and clerks. Historically, many former human computers became the first programmers; in the game, programming is the player's job, so this appears as a historical note rather than a staff role.
- **Your premises grow at scale:** a desk, then an office full of people, then a room of relay racks, then a tube machine, then a cabinet of boards, and finally a single chip on a board — all in the same top-down world.
- Earnings accrue while the game is running. Offline earnings are off by default; optional and capped if enabled.
- **Save states are allowed in career mode** (§10.3), including reloading after a wrong answer or a failed commissioning. The game doesn't punish experimenting.

**What exists so far (M3b).** The career core is `core/career.c`, driven entirely through the `career.*` commands (§11); the GUI will use the same calls.
- **One deterministic model.** The office runs on a clock in milliseconds. The GUI advances it with the wall clock; headless clients advance it explicitly (`career.advance`). Everything random (which orders arrive, their numbers, how long a page takes a member of staff, their mistakes) comes from a generator seeded from the project's `seed`. The same actions at the same office times give the same career.
- **Orders** are pages on a stack (the top is the newest). There are always at least `min_stack` (4) waiting: below that, or when a member of staff is waiting at the stack for work they can do, the next page comes within `refill` (1.5 s), and someone waiting gets a whole armful (`take` pages) of work they can do, even on a full stack. Otherwise a new page arrives every `arrival` (8 s) until `max_stack` (20) are waiting. Customers choose among the job types open to you, with newer kinds a little more likely: a type opens after a number of pages answered, and some need the typewriter. A page is a calculation (`23 + 58 =`); the game computes the answer.
- **Answering**: right answers pay; wrong ones pay nothing. The opening jobs (small sums $3, small multiplications and divisions $3.50) pay for a human computer ($45) after about fifteen pages; two-figure sums and differences come next, then, with the typewriter, long multiplication and division and finally columns of four figures ($15).
- **Staff**: a hired human computer walks to the stack (`walk`), takes up to `take` pages, walks back and works through them (the job's human time ×0.8–1.2 each, with `mistakes` per thousand wrong), then goes back for more, or waits at the stack if it is empty. Wages are paid every office minute while anyone is employed. Operators exist (era 1) but have nothing to run until machines can be built (M3b.4).
- **Shop**: the typewriter, and era 1's crate of relays, switches and lamps (buying it opens era 1).
- **Machines** (`career.machine.build`): the parts of a chip (and the chips in it) are bought at the data's prices (power and wiring are free) and the design is copied, frozen, into `machines/NAME.machine`. Changing or deleting the design afterwards doesn't affect the machine.
- **Commissioning** (`career.machine.commission`, with a machine, a coding sheet and a job type): the game runs `samples` sample jobs (8) through the frozen design on the simulator, as an operator would: switch on, set each input's switches one at a time (`operator_switch`, 1 s each, only those that change), carry out the `start` steps, read the lamps. Every sample must come out right. The time per job is what the simulation took plus reading the lamps (`operator_lamp` each) and handling the page (`operator_page`). Sample numbers come from the career's generator, so commissioning is repeatable. A machine that fails stays as it was; a refusal says which sample went wrong and what the lamps showed.
- **Operators**: a commissioned machine is run by one operator; idle operators take machines nobody runs (on hiring, commissioning or a firing). An operator walks to the stack, takes pages of their machine's job type only, and works each in the measured time, always right. Machine work (`requires machine`) only arrives once a machine is commissioned for it, and human computers leave it alone (the player can still answer it by hand).
- **Grants** run the grant's test bench (a file under `data/grants`, whose `test` line names any chip) on the player's chip, after checking that every part, in the chip and in the chips it contains, belongs to an era reached so far. Each pays once.
- **Events** (pages arriving, money earned, mistakes, wages, hires, purchases, grants, a new era) are numbered so clients can poll them (`career.events`); actions also return the events they caused.
- **Game data** lives in text files under `data/` (`data/career/*.txt`), compiled into the binary at build time so players can't edit them casually. Blocks of `key value` lines between `career` / `job ID` / `item ID` / `role ID` / `grant ID` and `end`; money in dollars and cents, times with units. Every number is a placeholder until playtesting.

---

## 3. Architecture overview

```
┌──────────────────────────────────────────────────────────────┐
│                     clackworks (binary)                      │
│                                                              │
│  ┌────────────┐   ┌─────────────┐   ┌──────────────────────┐ │
│  │  SDL3 GUI  │   │  Headless   │   │  MCP server (stdio)  │ │
│  │  frontend  │   │  JSON lines │   │  --mcp               │ │
│  └─────┬──────┘   └──────┬──────┘   └──────────┬───────────┘ │
│        │                 │                     │             │
│        └────────── command layer (api/) ───────┘             │
│                          │                                   │
│  ┌───────────────────────▼────────────────────────────────┐  │
│  │                    libclack (core/)                    │  │
│  │  model · files · elaboration · router · sim tiers 0-2  │  │
│  │  timing/STA · devices · eras · save states · tests     │  │
│  └────────────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────────────┘
```

- **`core/` (libclack)** — pure C17, **no SDL dependency**, no global state (everything lives in context structs, so several simulations can coexist). Owns the design model, file I/O, simulation, devices and era rules.
- **`api/`** — the command layer: one function per protocol command, operating on a `ClackSession`. The GUI, headless mode and MCP mode are all thin clients of this layer. **Rule: no feature exists only in the GUI.**
- **`gui/`** — SDL3 frontend: editor canvas, panels, device windows, sounds.
- **Modes of the single binary:**
  - `clackworks` → GUI
  - `clackworks --headless [project]` → JSON Lines on stdin/stdout
  - `clackworks --mcp [project]` → MCP server on stdio
  - `clackworks --listen <port>` (GUI or headless) → also accepts protocol connections on `127.0.0.1:<port>`, so an MCP instance can attach to a running GUI and the user and Claude can play together (`clackworks --mcp --attach <port>`).

### Suggested source layout
```
CMakeLists.txt
core/      model.c chipfile.c elaborate.c router.c
           sim_switch.c sim_gate.c sim_cycle.c extract.c timing.c sta.c
           eventq.c parts/*.c devices/*.c memory.c tape.c
           era.c milestone.c testbench.c savestate.c
           career.c jobs.c sheet.c office.c handwriting.c
api/       commands.c protocol_jsonl.c mcp.c net_listen.c
app/       main.c (the single binary: argument parsing and mode selection)
gui/       canvas.c panels.c devices_view.c waveform.c sound.c ...
data/      eras/  milestones/  datasheets/  fonts/
third_party/  cJSON, stb_image_write, miniz, (Nuklear or microui), stb_truetype
tests/     unit/  circuits/  perf/
examples/  reference projects (relay adder → tube counter → transistor CPU); they are
           solutions, so the game loads them only in a debug mode
docs/
```

---

## 4. The circuit model

### 4.1 Primitives (the only built-in parts)

| Part | Era | Pins | Notes |
|---|---|---|---|
| `VDD` / `GND` | 1 | P | Supply 1 / 0. Any number; all are the same global rails. |
| `RESISTOR` | 1 | A, B | Parameter `r` (low / medium / high, or a number). Used for pull-ups, tube plate loads, diode logic, current limiting. |
| `PULLUP` / `PULLDOWN` | 1 | P | Shortcuts: a resistor to a rail. |
| `CLOCK` | 1 | era 1: contact `COM`/`NO`; era 2+: Q | Square wave source: period, duty, phase. In era 1 it is a motor-driven cam that opens and closes a contact (with bounce); from era 2 an electronic oscillator with a logic output. Maximum frequency is era-limited. |
| `RELAY` | 1 | `C1`, `C2` (coil); per pole: `COM`, `NO`, `NC` | Parameter `poles` (1–4). Energised coil connects COM–NO, otherwise COM–NC. Mechanical timing and bounce (§5.4). |
| `DIODE` | 2 | A (anode), K (cathode) | Conducts one way only (§5.2). |
| `TRIODE` | 2 | P (plate), G (grid), K (cathode) | Conducts plate→cathode when the grid is 1: a controlled one-way switch. |
| `DELAYLINE` | 2 | IN, OUT | Delay-line memory element (§7.3). |
| `CORE` | 2 | `X+`, `X-`, `Y+`, `Y-`, `INH`, `SENSE` | Magnetic core (§7.3). |
| `NMOS` | 3 | G, A, B | Conducts A↔B when G=1. A/B symmetric. Parameter `w` (width, default 1; hidden in the UI until era 5 or when an "advanced parts" option is on). |
| `PMOS` | 5 | G, A, B | Conducts A↔B when G=0. Parameter `w`. Weaker than NMOS. |
| `CAP` | 5 | P | Storage capacitor: adds capacitance and charge leakage to a node (§7.3). |
| `FUSE` | 5 | A, B | Fusible link: conducts like a wire until it is **blown**. It is a load (§5.4): once energised for longer than its blow time, it opens for good. Used for programmable ROM (§7.2). A blown fuse survives power cycles and can't be restored. |
| `PIN` | 1 | — | Chip interface marker (in / out / inout, width). |
| `SPLIT` | 1 | bus ⇄ bits | Splits/joins a bus into narrower wires. Wiring only. |
| `PROBE` | 1 | P | Shows the value of a wire or bus (hex for buses). Probed signals can be added to the waveform viewer. Drawn in the era's style (a test lamp, later an oscilloscope probe). |
| I/O devices | 1+ | various | See §8. |

Everything else (gates, latches, flip-flops, adders, ALUs, registers, decoders, memories, CPUs) is built by the player as **chips**.

Every part is drawn and simulated **at its real physical size** (§4.4): a relay is centimetres long, a transistor on an era-6 chip is about a micrometre. Early machines are naturally huge, with long wires; later ones need deep zoom to see at all.

### 4.2 Chips (hierarchy)
- A **chip** is a named, reusable schematic with interface pins. Chips may contain primitives and instances of other chips (no recursion).
- Editing a chip definition updates every instance.
- A chip has a **physical form** chosen by the player: a relay rack panel or board (era 1), a tube chassis (era 2), a circuit board (era 3+), or an integrated chip (era 4+, §5.5). Its pins sit on its edge (connector terminals, board edge contacts, package legs) according to each pin's `side` and declaration order. Its size is the area its contents actually occupy plus a margin, so a chip full of relays is big and a die full of transistors is tiny.
- The project has a **top-level chip** (the "board"), where I/O devices usually live.
- **Library:** a personal library shared across projects (in the platform's user data folder) holds two kinds of entries, built from any parts:
  - **chips**, placed as instances: editing the chip updates every instance;
  - **patterns**, groups of parts and wires (and chip instances) pasted as plain parts you can then edit freely, for the things you build again and again without wanting a new chip.

  A project keeps its own copy of each library entry it uses, so projects stay self-contained; the editor shows when a library entry has a newer version and offers to update.
- **Array placement:** place N copies of a part, chip or pattern at a regular spacing, with a bus pin split across the copies (bit i to copy i) or shared by all of them, e.g. eight copies of your 1-bit register cell wired as an 8-bit register. This saves the repetitive work without designing anything for the player.

### 4.3 Wires, buses and nets
- Positions are physical (see §4.4). Parts have a position, rotation (0–3) and optional mirror.
- **Everything sits on a grid of squares** (one square per grid step): every pin is in the middle of a square, parts cover whole squares, and wires run from square to square across or down, never diagonally (a chip file with a diagonal wire is refused).
- **Geometric wires** are polylines on the grid with a width (1–64 bits). Connectivity rules:
  - a wire endpoint connects to any pin or wire point on the same grid cell;
  - an endpoint lying on another wire's segment forms a T-junction (connected);
  - crossing segments do **not** connect.
- **Wires are drawn by hand**, square by square, like laying a belt: the player drags across the board and the wire follows (`edit.wire.draw`). Since wires join only at their ends, the drawn path is cut where it should join: where it **turns on top of another wire** and where it **passes over a pin**. Going **straight across** a wire crosses it (drawn as a little bridge). Squares that run along an existing wire are already wire and are left out. A wire may end on nothing (a `dangling_wire` warning, not an error). Rubbing out a square (`edit.wire.erase`) cuts the wires there. Moving or deleting a part on the board leaves its wires where they were drawn; nothing is routed for the player.
- **Abstract nets** (no geometry) are also allowed: `net n1 = p1.G, p2.G, A`. The editor draws them as thin "ratsnest" lines until routed. This lets text-first authors (and Claude) build circuits without placing every wire corner.
- **Wire length** (for timing) = routed physical length; for abstract nets, the half-perimeter of the bounding box of the connected pins (a standard estimate), unless an explicit `length` is given.
- **Router** (core): `connect` can auto-route a wire between two pins using A* on the snapping grid, avoiding parts and preferring few bends. Used by the protocol (scripts and agents); the drawing board itself never routes. Rules: the route keeps off part bodies and other pins; it may cross existing wires at right angles (crossings don't connect) but never runs along one, turns on one or touches the end of one, since any of those would join the new wire to it. Every bend costs as much as a few grid steps, so routes come out with few corners. Both ends must be on the grid.

### 4.4 Physical scale
Everything in the game exists at real scale, seen from above.

- **Coordinates** are `int64` **nanometres** internally (room for machines tens of metres long and features a few nanometres wide). Files write them with units: `at 12.7mm,5.08mm`, `at 3.5um,1um`.
- **Snapping** follows the context, the way real hardware was laid out: a few millimetres on relay panels and tube chassis, the 2.54 mm (0.1 inch) pitch on circuit boards, and the era's **minimum feature size** on a chip die.
- **Sizes** come from the era data files, roughly from real parts. Illustrative values:

  | Part | Approx. footprint |
  |---|---|
  | Teleprinter, tape punch (desk devices) | 40–50 cm |
  | Mercury delay line | ~1 m long tube |
  | Relay | ~4 × 2.5 cm |
  | Vacuum tube (seen from above) | ~3 cm circle |
  | Lamp, toggle switch | 1–2 cm |
  | Core (memory ring) | ~1–2 mm |
  | Discrete transistor (era 3, metal can) | ~5 mm |
  | Transistor on a chip die | ~25 µm (era 4), ~8 µm (era 5), ~1.5 µm (era 6) |

  From a relay to an era-6 transistor is a factor of about 30,000 in length.
- **Layers of scale:** micro-scale parts (die transistors, on-chip wires) can only be placed **inside an integrated chip's die**. The die sits in a package (a few millimetres to centimetres, with legs at board pitch), and the package sits on a board. Signals cross between scales only through package pins, as on real hardware.
- **Wires have physical widths too:** board wiring around a millimetre, on-chip wiring at the process's feature size.
- **Placeholders until the era data files exist (M3):** snapping pitch 5 mm on panels and chassis, 2.54 mm on boards, 1 µm on dies; part footprints are small fixed layouts in grid steps (a relay is 6 steps wide, its coil pins on the left and its contacts on the right; a chip instance has its pins 2 steps apart along each side). Rotation turns clockwise with y pointing down; mirroring flips left-right before rotating.

### 4.5 Elaboration
Before simulating, the design is **flattened** into a netlist: arrays of elements (switch contacts, transistors, diodes, triodes, resistors, coils, special parts) and nodes (nets), with devices attached. Instance paths are kept in a side table for probing and error messages: `top/cpu/alu/Y` (a pin of an instance, or a net inside it), `top/cpu/alu/n7.G` or `top/cpu/alu/n7/G` (a part's pin), `top/cpu/k1` (a relay or lamp). The leading `top/` may be left out. A node answers to all its names; listings and messages use the shallowest one, preferring a pin over a net over a part pin.

Elaboration reports **diagnostics**. Errors stop simulation: `unknown_chip`, `unknown_part`, `unknown_pin`, `recursive_chip`, `too_deep`, `supply_short` (VDD wired to GND), `not_on_die` (a relay, lamp or tube on a die), `integrated_not_die`, `die_outside_chip` (a die used anywhere but inside another die or an integrated chip). Warnings don't: `floating_input`, `unconnected_pin`, `width_mismatch`, `dangling_wire`, `input_on_supply`. Each carries the chip, the line in its file and the instance path. A chip used many times reports a problem in its own definition once.

M3 always elaborates the whole design (fast enough so far); incremental elaboration waits for the M5 measurements. Elaboration also precomputes per-node capacitance and wire length (§5.5). It is incremental where practical (re-elaborate only the changed chip's instances), but a full re-elaboration must stay well under ~100 ms for a CPU-sized design.

---

## 5. Tier 0 — switch-level simulation (the ground truth)

All basic parts are modelled as switches, one-way switches and resistors. This tier is the reference: the other tiers must agree with it (§6.5).

### 5.1 Element kinds

| Kind | Parts | Conduction |
|---|---|---|
| Controlled two-way switch | `NMOS`, `PMOS`, relay contacts | A↔B when the control condition holds |
| One-way element | `DIODE` | always on, one direction |
| Controlled one-way element | `TRIODE` | on when grid = 1, one direction |
| Resistor | `RESISTOR`, `PULLUP`, `PULLDOWN` | always on, both directions, resistance `r` |
| Control inputs | MOS gate, triode grid | sense node values; draw no current |
| Loads | relay coils, lamps, nixie digits, fuses, magnets inside devices | resistive; energised when they get enough of the supply voltage (§5.4) |

All transistors use the same MOS-style switch model, even in eras 3–4 when real machines used bipolar transistors: the switching behaviour that matters for logic is the same.

### 5.2 Node values and resolution
Each node has a value in {`0`, `1`, `X`} plus a flag saying whether it is currently driven or only holding charge.

When an element's conduction changes, recompute the **connected group** around it: the nodes reachable through conducting elements (flood fill, stopping at rails).

Inside a group, values are decided by **path resistance**, which unifies strong drivers, pull-up resistors and ratioed logic:
- For each node, find the lowest-resistance conducting path to a 1-source and to a 0-source (Dijkstra over the small group). Sources are rails, input pins, device outputs, and outputs of higher-tier regions (§6.4).
- **One-way elements:** a `DIODE` (or a conducting `TRIODE`, anode = plate) passes a 1 from anode to cathode and a 0 from cathode to anode, never the reverse. A signal also can't enter a one-way element from a node the opposite value clearly holds: a diode whose anode is pulled hard to 0 passes no 1 on, whatever path a 1 could take to that anode. (Without this, a diode AND feeding a diode OR would see a "1" through the AND's pull-up even while an input holds the AND at 0.) Groups with one-way elements are therefore searched again with this blocking until the values stop changing, usually once more; two-way elements carry the opposite value along too, so the ratio rule below already covers them.
- If only one kind of source is reachable → that value.
- If both are reachable: the node takes the value of the clearly stronger path (resistance ratio ≥ `ratio_min`, default 4), as when a transistor overpowers a pull-up resistor. Otherwise → `X` ("fight"). If both paths are strong (both below `R_short`), it is a **short circuit**: affected nodes become `X`, the short is reported as a diagnostic with its location, and the simulation continues.
- No source reachable → **charge sharing**: nodes keep their value if they agree; if they disagree, the value goes to the larger total capacitance (ties → `X`).
- A control input at `X` means "maybe conducting". Rather than trying every combination, the group is resolved twice: once with only the elements that surely conduct (**definite**), once with every element that might (**possible**). Nodes where the two disagree become `X`. This is conservative: it can give `X` where trying every combination would find a value, never the reverse.
- **Diode level drop** (realism setting, default on): each diode on the winning path counts one level drop. More than `max_drops` (era data, e.g. 2) without amplification → `X` ("signal too weak", reported as a diagnostic). Triodes and transistors amplify: their outputs are fed afresh from a rail through the plate or pull-up, so the count starts again after them. Real diode logic needs amplifiers every few stages; so does the game's.
- **Leakage:** floating nodes decay after a leak time. Default: off for ordinary nodes, on for `CAP` nodes (§7.3).

(This is close to the approach of well-known switch-level simulators of real CPUs, extended with resistances and one-way elements; groups are usually small, so recomputation is cheap.)

### 5.3 Events and delays
- Time is an `int64` tick count, **1 tick = 1 ps**. This covers relay times (milliseconds = 10⁹ ticks) and modern gates (a few ps) in one scale, with centuries of headroom.
- When a group resolves, each node whose value changes gets a **pending change** at `t + delay(node)` (§5.5).
- When the change fires: the node's value updates, and every element controlled by that node updates its conduction (for relays, after their mechanical delay), which triggers group recomputation.
- **Inertial delay:** if a node's pending change is superseded before it fires, it is cancelled. Pulses shorter than the delay are swallowed, as on real gates. Implement with a per-node pending slot plus a generation counter, so stale queue entries are ignored.
- **Event queue:** a binary heap at first; a **hierarchical timing wheel** if M5's benchmarks call for it (delays range from 1 tick to ~10¹⁰ ticks), with an overflow heap for very far events. Ordering within one tick must be deterministic (e.g. by insertion sequence).

### 5.4 Loads and relays
- **Loads** (relay coils, lamps, nixie digits, fuses, the magnets inside electromechanical devices) are **resistive elements** in the connected group, with a resistance `R_load` per load type. They take part in value resolution like resistors: a lamp from a node to GND acts as a pull-down, as it does on real hardware. One-way loads (an LED, a nixie digit) conduct only forwards, like a diode.
- **Energised = it gets enough of the supply voltage.** Each node's voltage is estimated from the same shortest paths the resolver already computes (§5.2), as a divider: `V = R0 / (R0 + R1)`, where `R1` and `R0` are the resistances of the best paths to a 1-source and to a 0-source (paths through the load itself included). A load is energised by the voltage across it, `|V(a) − V(b)|` (forward only for one-way loads); a terminal no source reaches carries no current. A load fed through a high resistor or a long diode chain gets too small a share and stays off: relays and lamps need real current. A load shunted by a closed contact sees no voltage and releases, as in real relay logic. (Implemented in M1; an earlier draft used `R_load / (R_up + R_load + R_down)`, which can't see a shunt.)
- **Thresholds and hysteresis:** a load turns on when `v ≥ v_pull` and off when `v < v_hold` (per load type, in the era data; e.g. 0.7 and 0.3 for relays), as real relays pull in at a higher voltage than they need to stay in. Consequences that match real hardware: two identical coils in series don't pull in; a relay can be held through a series resistor once it has pulled in; sneak paths through other loads add resistance and usually stay dark (and diodes block them, as in real relay design). Lamps use a single threshold.
- If a load's state is uncertain (an `X` upstream makes it energised one way and not the other), it keeps its current state and a diagnostic is raised.
- This load model is a first proposal, to be validated in M1–M2 against classic relay circuits (§16).
- **Relay coil:** a load; the relay's contacts follow it with mechanical timing:
  - **Mechanical timing** (era data, per relay; defaults): pull-in 5 ms after energising, drop-out 3 ms after de-energising, counted until the armature lands. The last ~1 ms of that is transit, with both contacts open (break-before-make): the contacts it was holding open as it leaves, the others close as it lands. If the coil changes back before the armature leaves, the move is cancelled; if it changes during transit, the armature lands and then starts back.
  - **Contact bounce** (realism setting, default on): on closing, a contact opens and closes a few times over ~1 ms (seeded random pattern). The same applies to every mechanical contact in devices (switches, buttons, tape reader pins, teleprinter keyboards).
- A relay that switches its own coil off oscillates (a buzzer) — a classic first experiment, and a test case.

### 5.5 Timing model for electronic parts

Two selectable models (project setting; default `physical`):

**`unit`** — every node change takes exactly 1 tick (relays too). Useful for debugging logic without timing effects.

**`physical`** — simplified RC (Elmore-like) delay:

```
delay(node) = max(1, round( K · R_path(node) · C(node) + T_wire · length(node) ))
```

- **C(node)** (precomputed at elaboration):
  `C = C_gate · Σ(w of MOS gates on node) + C_grid · (triode grids on node) + C_diff · Σ(w of MOS A/B terminals on node) + C_wire(layer) · length(node) + C_cap (CAP parts) + C_pin` (device inputs, chip package pins). Lengths are physical, and `C_wire` depends on where the wire is (board wiring vs on-chip wiring), so long board wires are expensive and short on-chip wires are cheap — automatically.
- **R_path(node)**: resistance of the winning path from §5.2. Element resistances: `R_n / w` (NMOS), `R_p / w` (PMOS), `R_triode`, `R_diode`, resistor values; relay contacts ≈ 0. Series elements add up, so a NAND's series pull-down is naturally slower than an inverter's.
- **T_wire · length** — propagation along long wires.
- Charge-sharing changes use the largest R in the group.
- The formula is evaluated in integer or fixed-point arithmetic, never floating point, so delays are bit-identical on every platform (§1).

Constants come from the era's **process** (in the era data files), with per-project overrides in `timing.cfg`. Since geometry is physical, the constants should be too (ohms, femtofarads, micrometres), calibrated so typical switching times match §2.1. Illustrative relative values for the era-6 process:

| Constant | Value | Meaning |
|---|---|---|
| `R_n` | 1.0 | NMOS on-resistance at w=1 |
| `R_p` | 2.0 | PMOS on-resistance at w=1 (weaker) |
| `C_gate` | 1.0 | MOS gate capacitance per unit width |
| `C_diff` | 0.5 | Source/drain capacitance per unit width |
| `C_wire` | per layer | Wire capacitance per µm (board and die values differ) |
| `T_wire` | per layer | Propagation time per µm |
| `K` | 5.0 | Scale to ticks |

Each era's process sets these (and `R_triode`, `C_grid`, `R_diode`…) so that typical switching times match the table in §2.1.

**Integrated chips** (unlocked in era 4): an integrated chip is a **die**, a tiny area where the player places micro-scale transistors and wires at the era's process size, inside a **package** with legs at board pitch. Its contents must be electronic parts from era 3 on (no relays, tubes, cores or delay lines). Effects follow from the physics, with no special factors:
- its parts and wires are micrometres apart, so its insides are much faster than the same circuit built from discrete parts on a board;
- each era's process has a smaller feature size and lower capacitances, so the same design gets faster as eras pass (a playable Moore's law);
- its pins get **pad capacitance** and connect to long board wires, so driving signals off-chip stays comparatively slow — as on real chips.

Consequences the player will discover:
- heavily loaded wires (a clock reaching every flip-flop) are slow → **buffers** help;
- long wires are slow, so compact layouts and integration pay off;
- **wider transistors** (`w` > 1) drive harder but load their own driver more — a real sizing trade-off;
- glitches appear where paths into a gate have unequal delays.

### 5.6 Power
The game has **no reset command**. The board has a **power switch**, like a real machine; a reset button, if the player wants one, is a circuit they build.

- **Power off:** every node is unpowered (shown dark), relays drop out, devices that belong to the machine stop.
- **Power on:** rails come up at the power-on instant. In physical timing every node starts at **0 V**, as real nodes do while the supply ramps up, and the circuit settles from there. Latches and flip-flops then fall into a state decided by **manufacturing variation** (below), as real ones do. Project setting `X` gives strict debugging (everything starts unknown).
- **Manufacturing variation:** every element of a built machine differs slightly from nominal: a fixed **mismatch** (default ±3%, seeded per machine) on resistances and relay timings, plus a small **jitter** (default ±0.5%) drawn anew at each power-on. Mismatch breaks the symmetry of perfectly balanced circuits the way it does in real hardware: a cross-coupled latch resolves because one side is a little faster. A given machine therefore tends to wake up the same way every time, while only nearly balanced latches (mismatch smaller than jitter) vary between power-ons — like the power-up pattern of real SRAM, used as a hardware fingerprint. It also resolves races during a run (an SR latch released from S = R = 1). The event-driven model reproduces the outcome of metastability, not its analog lingering.
- **Unit timing** has identical delays everywhere, so it can't use mismatch: there, every node starts with a **random value** and the electronics settle in a random (seeded) order at power-on, each group's new values applied at once, which breaks symmetric oscillations. A circuit that never settles (an oscillator) stops after a budget and carries on as a normal timed simulation. Physical timing with variation switched off (mismatch and jitter both 0, for exact timing tests) powers on the same way.
- **What survives a power cycle:** ROM contents, core states, tapes (and where they sit in readers), flash contents, switch positions. RAM made of transistor or tube cells does not.
- **Power-on reset circuits** are up to the player: e.g. a relay with a slow drop-out, or (era 5) a resistor charging a `CAP`, holding a reset line for a moment after power-on.
- External devices (teleprinter, terminal, monitor, keyboard) have their own power and keep their state (paper, screen contents) across a power cycle of the machine.

### 5.7 Performance target (tier 0)
≥ 10 M events/s single-threaded on a modern desktop CPU. Data in struct-of-arrays layout; no allocation in the hot loop. Relay and tube machines are slow in real life, so they are cheap to simulate in real time; the tiers below matter mostly for eras 4–5.

---

## 6. Faster tiers — compiling the player's circuit

Player circuits are arbitrary, so speed comes from **automatically deriving** faster forms from the player's own parts. The derived forms are correct by construction and checked against tier 0 by tests.

### 6.1 Tier 1 — gate-level event-driven (timing-accurate)
**Gate extraction:**
1. Partition the flat netlist into **channel-connected components** (CCCs): elements connected through their conducting terminals (switch contacts, transistor A/B, diodes, triode plate/cathode, resistors), cut at rails. A CCC's inputs are the nodes driving its control inputs (gates, grids, coils); its outputs are its nodes that feed other control inputs or pins.
2. For each CCC with few inputs (≤ 8), **evaluate it exhaustively with the tier-0 resolver**. If every input combination gives a strongly driven `0`/`1` on every output (no floating, no fights, no shorts, no weak levels), it is a **static gate** → store its truth table.
3. Otherwise (pass-transistor tricks, dynamic/charge-based logic, buses with multiple drivers, too many inputs) the CCC stays at tier 0. CCCs controlled by relay coils also stay at tier 0 while contact bounce is enabled. Special parts (`DELAYLINE`, `CORE`, `CAP`) are always simulated natively.
4. Deduplicate identical truth tables (most CCCs are NOT/NAND/NOR/AOI shapes) so they share evaluation code.

**Timing:** each extracted gate gets separate **rise and fall delays per input→output**, computed from the physical model with its actual output load (fan-out + wire), or the relay's mechanical delays. Tier 1 is still event-driven with inertial delays, so **glitches and races are preserved**.

**Target:** 5–10× faster than tier 0.

### 6.2 Tier 2 — cycle mode (fastest, timing checked statically)
For running programs. Glitches are not simulated; correctness is checked by static timing analysis.

- The simulation advances **from clock edge to clock edge**. External inputs (switches, device outputs) are sampled at edges; devices whose timing is not tied to the CLOCK (keyboard clock, serial bit timing, monitor sampling, tape readers) are scheduled as events between edges, which splits the cycle into sub-steps.
- At each edge, the gate network **settles with unit (delta) delays**: each gate takes 1 delta, the network iterates until stable. Delta ordering preserves the usual clock-before-data behaviour of master-slave flip-flops built from gates (the inverted clock closes the master before new data can arrive through ≥ 2 gates).
- Acyclic cones between state-holding loops are **levelized and compiled** into a flat instruction stream (bytecode evaluating truth tables, ideally bit-parallel). Loops (latches, flip-flops) are detected as strongly connected components and iterated to a fixed point.
- No fixed point (an oscillator) → the region falls back to tier 1, and the game warns.
- **Static timing analysis (STA)** using the tier-1 delays reports the critical path, **max clock frequency**, and setup/hold risks. If the CLOCK period is shorter than the critical path, tier 2 results are flagged **invalid** ("timing violation — real hardware would fail here"), and the player can drop the region to tier 1 to watch it fail.

**Target:** a small 8-bit CPU (~1–2k gates) at ≥ 1 MHz equivalent clock.

### 6.3 Tier selection
- Per-chip-instance setting: `auto` (default), `0`, `1`, `2`. `auto` = the highest tier that applies.
- Global switch in the UI: **Detailed** (everything tier 0), **Accurate** (tier ≤ 1), **Fast** (tier ≤ 2).
- Switching tiers happens between ticks, preserving node and state values (state elements are mapped back to their nodes).

### 6.4 Mixed-mode boundaries
- A higher-tier region driving a tier-0 node acts as a strong source (with its computed delay).
- A tier-0 node feeding a higher-tier region is read as `0`/`1`/`X` when it changes.
- `X` propagates conservatively through truth tables (if the output depends on an `X` input → `X`).

### 6.5 Equivalence testing (mandatory)
For every reference circuit in `tests/circuits/`, run random input sequences through tier 0, tier 1 and tier 2 (when the clock period is valid) and require identical settled values at sample points. This is the safety net for the whole fast-mode design.

### 6.6 Risk note
Tiers 1–2 are the riskiest part of the project. The **performance checkpoint** milestone (§14, M5) exists to validate them on a real CPU before the UI is built. The exact tier-2 implementation may change based on those measurements.

---

## 7. Memory

### 7.1 Scaled memories

There is **no built-in RAM part**. Any chip the player builds goes into their library (§4.2) and can be reused anywhere. Memories go one step further: a memory is the same cell repeated, so once you have built a small one, building a bigger one teaches nothing new. **The game lets you place a bigger version of *your own* memory design without building it.** If you can build 512 bytes, you can place 2 MB. This works with any random-access memory the player builds, whatever its technology: relays, tubes, core planes, transistors, DRAM.

1. **Build** a memory chip, e.g. 16×8 or 512×8: your own cell, address decoder, read/write circuitry.
2. **Declare it a memory** by assigning pin roles: address bus, data in / data out (or bidirectional data), write enable, chip select / output enable, clock if synchronous, each with its active level. Roles are declared by the player, not guessed.
3. **Verification.** The game runs a memory test on the original design (tier 0 or 1): walking ones and zeros, address uniqueness, every cell written and read back. It also measures timing: address-to-data delay, minimum write pulse, setup and hold. If a test fails, it shows which one, with the addresses and values involved.
4. **Place scaled instances** from the library: choose the number of address bits; the data width is the original's or a multiple of it (copies side by side). The scaled block behaves through its pins exactly like your verified design: same pin roles, polarities, synchronous/asynchronous behaviour.
5. **Timing scales physically.** Access delay = measured delay + extra decoder levels (log₂ of the size increase) + longer word and bit lines (∝ √ of the size increase). Bigger memories are slower, as real ones are.
6. **Inside view:** zooming in shows cell values read-only (like wire colours), and you can open the original design you built.
7. Scaled blocks are always simulated natively (an array plus the timing model); they are never expanded to parts, even in detailed mode.
8. **Volatility follows the technology:** scaled memories built from transistor or tube cells start with **random contents** at power-on (§5.6) and lose them at power-off; core-based ones keep their contents, as real core memory did.

Editing the original design re-runs verification and updates every scaled instance (or flags them if verification now fails).

### 7.2 ROM
A ROM is a grid where **each bit is the presence or absence of a part** at a crossing: a diode (era 2, diode-matrix ROM) or a transistor (era 3+, mask ROM). Real early ROMs were made exactly this way. The same scaling applies: build a small ROM, declare its pin roles, verify it, then place larger instances.

- The contents are part of the circuit: setting a bit means placing or removing that part. The editor offers a **cell grid view** of a ROM where clicking a cell (or click-dragging across cells) adds or removes it.
- **Clicking is the only way to set ROM contents** — except fuse PROMs, below, which the player's own circuit programs. There is no import, no paste of data, no text format, and no bulk command in the protocol. Duplicating a ROM instance copies its contents (they were still clicked in).
- Contents are not stored in the `.chip` text: they live in `roms/*.romcells`, a binary file per ROM instance with a checksum header. A file modified outside the game is refused (warning, with an option to clear the ROM). This is a speed bump, not security: the point is that the game offers no path from text to ROM contents.
- `chip.write` (and hand-edited `.chip` files) never touch ROM contents; an existing ROM instance keeps its contents when its chip text is rewritten.
- Contents survive power cycles — the running machine cannot change them. A ROM is how boot code (for example the player's monitor program) survives power-off.
- **Fuse PROM (era 5):** a ROM whose crossings each hold a diode or transistor in series with a `FUSE` (§4.1). It starts with every bit present; the player's **own machine** programs it by driving enough current through chosen fuses to blow them, through a programming circuit the player also builds. Blown fuses are permanent: a mistake ruins the chip, and in the career a new one must be bought. Fuse states are stored in the ROM's `.romcells` file like clicked cells. A scaled PROM declares its programming pins as an extra pin role and is programmed through them like the verified original. Historically, fusible-link PROMs became available around 1970, just as monitor programs in ROM became common; before that, fixed programs were short (an EDSAC-style bootstrap, a front-panel loader) and clicking them in is both authentic and quick.

### 7.3 Memory parts of their era
- **`DELAYLINE`** (era 2): bits travel through it as pulses, like sound in a mercury tube. `OUT` reproduces `IN` delayed by `T` (parameter, up to an era limit, e.g. 1 ms). Pulses shorter than a minimum width are lost and edges jitter slightly (seeded), so a memory needs a circuit that **re-times and recirculates** the bits — the player builds it. Capacity = delay × bit rate.
- **`CORE`** (era 2): a magnetic ring with a stored state (+/−). Drive inputs represent half-currents through the ring: `sum = (X+ − X−) + (Y+ − Y−) − INH`. If `sum ≥ +2` the core flips to +; if `sum ≤ −2` it flips to −. A flip emits a short pulse on `SENSE` (output, wired-OR with other cores). Writing needs coincident X and Y currents (inhibit to write a 0); **reading is destructive** (drive towards −, watch for a sense pulse, then write the value back). Cores keep their state across power cycles. Switching time ~1 µs (era data).
- **`CAP`** (era 5): adds storage capacitance to a node, with charge leakage after a leak time (milliseconds, slightly different per capacitor, seeded). Used for **DRAM** cells, which forget unless the player's circuit refreshes them. Reading a cell is the tricky part: real DRAM connects a tiny cell capacitor to a large bit line and uses a sense amplifier to detect the small voltage change. **Planned approach:** extend charge sharing so that two equalised bit lines (connected together while one was 0 and the other 1) hold a **middle value `M`**; connecting a cell to a line at `M` makes it **lean** (`M0` / `M1`); a player-built cross-coupled sense amplifier, when enabled, resolves the lean into a full 0/1, and `M` seen by any other control input counts as `X`. Details designed in M10 and validated with a reference DRAM test circuit.

---

## 8. I/O devices

Devices are native parts with **pins** that behave like real hardware with low-level, timing-sensitive interfaces. The player writes **drivers** for them: either controller circuits, or software on their computer that toggles and samples the pins at the right times (bit-banging), or a mix. There is no built-in memory map: the player decides how devices connect to their machine.

Each device ships with a **datasheet** (`data/datasheets/*.md`, also viewable in-game) describing its pins, electrical behaviour and protocol timing, like a real component datasheet. Datasheets and milestone briefs (§2.2) are the only help the game gives.

General rules:
- **Electromechanical devices (eras 1–4) are wired like the real thing:** what they "output" is a **contact** (two or three terminals that a hole, key or switch connects), and what they "input" is a **load** (a lamp or magnet that acts when current flows through it, §5.4). A switch doesn't produce a 1; it connects two wires, and the player decides what flows through them.
- **Electronic devices** (the `PHOTOREADER`, and devices from era 5 on) have logic pins: inputs are high-impedance; outputs are push-pull or **open-drain** as the datasheet says (open-drain lines need a `PULLUP`, as on real buses).
- All device timing is in **sim time**. If the simulation runs slower than real time, devices slow down with it (keys queue, the monitor draws frames less often) rather than breaking.
- Each device is available from the era shown in §2.1.
- **No interrupt support:** devices only expose signals (a strobe, a sprocket pulse, a ready contact). Interrupts, if the player wants them, are designed into their own CPU.

### 8.1 Simple devices

| Device | Era | Pins | Behaviour |
|---|---|---|---|
| `SWITCH` | 1 | `COM1`, `NO1`, `NC1`, … per pole | Toggle switch (contact): COM connects to NO when on, to NC when off. Toggle with the mouse (or `devices.switch.set`). Parameter `poles` (1–4). Its position survives power cycles. |
| `BUTTON` | 1 | as `SWITCH` | Momentary contact: closed while pressed (`devices.button.press`, held for a given time, default 200 ms). |
| `TOGGLEBANK` | 1 | `COM` + `NO[N]` | A row of N toggle switches sharing a common terminal (front panels). |
| `LAMP` / `LAMPBAR` | 1 | `A`, `B` / `A[N]` + common `B` | Incandescent lamp(s): a load that lights when current flows (§5.4), with a slight glow-up/fade. |
| `NIXIE` | 2 | `ANODE`, `K0`–`K9` | Decimal display tube: a digit lights when current flows from the anode to its cathode. |
| `LED` / `LEDBAR` | 5 | `A`, `K` / `A[N]` + common `K` | LED(s): a one-way load (it also blocks reverse current, like a diode). |
| `SEG7` | 5 | a–g, dp + common | One 7-segment digit, common-anode or common-cathode variant; the player drives each segment (no built-in decoder). |
| `SPEAKER` | 6 | IN | Moves a speaker cone; the player produces sound by toggling it (SDL audio). |

**Contact bounce** (realism setting, default on): switches and buttons bounce for a few milliseconds of sim time when they change, as mechanical contacts do. The player has to debounce in hardware or software. (Relay contacts bounce since M2; hand switches don't bounce yet.)

### 8.2 Paper tape
Paper tape is the storage medium of eras 1–4. A **tape** is a physical object in the project: a strip of rows, each with up to 8 data holes plus a sprocket hole.

- **Making tapes** — the ways people really did it:
  - by hand: **clicking holes in the tape editor** (the hand punch);
  - by typing on a desk device: the **`KEYPERFORATOR`** (era 1) or a **`TELETYPE` in local mode** (era 4);
  - by the player's machine driving a punch (`TAPEPUNCH`, or a `TELETYPE` with its punch on).
- **No import:** no file import, no text format, no clipboard paste into devices. Typing goes key by key at the device's mechanical speed, from the real keyboard or the protocol's `keyboard.type`. Tapes are stored in `tapes/*.tape` (binary with checksum, refused if edited outside the game).
- **Using tapes:** the player puts a tape into a reader or punch (drag in the GUI, `tape.insert` in the protocol) — a physical action, like loading a real reader.
- **Tape loops:** a tape's ends can be glued together (and cut apart again), so a reader runs through it forever. This is how early machines repeated a calculation.

| Device | Era | Pins | Behaviour |
|---|---|---|---|
| `TAPEREADER` | 1 | contacts: `COM`, `H0`–`H7`, `SPROCKET`; load: `STEP+`/`STEP−` | Mechanical stepping reader. Sensing pins press against the row: where there is a hole, a pin goes through and connects `Hn` to `COM`. `SPROCKET` connects to `COM` while a row is in place. Energising the step magnet moves the tape one row (~10 rows/s, with contact bounce as the pins settle). |
| `PHOTOREADER` | 2 | logic: `D[8]` out, `SPROCKET` out, `RUN` in | Photoelectric reader: light through the holes onto photocells, amplified to logic levels (1 = hole). While `RUN` is high, rows pass continuously (~300 rows/s) with a `SPROCKET` pulse per row; the tape coasts a few rows after `RUN` drops, so the driver must stop in time. |
| `TAPEPUNCH` | 1 | loads: `M0`–`M7` + common `MCOM`, `PUNCH+`/`PUNCH−`; contact: `READYA`/`READYB` | Energise the magnets for the holes wanted, then the punch magnet: the row is punched and the tape advances. The `READY` contact opens while the mechanism is busy (~50–100 ms per row). |


### 8.3 `KEYPERFORATOR` — tape punch with a keyboard (era 1)
A desk device for preparing tapes, not connected to the machine (no pins). Put a blank tape in, type, take the punched tape out and load it into a reader.

- **ITA2 mode:** each typed character punches its 5-hole teleprinter code, with LETTERS / FIGURES shifts punched automatically as needed.
- **Row mode:** one key per hole position (8) plus a PUNCH key, for punching binary rows directly — machine instructions, as on the keyboard punches used for early computers' program tapes.
- **Mistakes:** backspace moves the tape back one row; the RUBOUT key punches every hole in that row, which readers and programs conventionally skip. (This is why ASCII's DEL character is all ones: it was made to punch over a mistake.)
- Mechanical speed limit (~10 rows/s, in sim time); keys typed faster are queued.

### 8.4 `TELEPRINTER` — era 1 text terminal
A teleprinter on a serial line, as used for the output of the earliest computers.

- **Pins (current loop, as real teleprinters):** `RX+`/`RX−` — the receiving magnet, a load: current flowing = "mark" (idle), no current = "space". `TXA`/`TXB` — the keyboard's sending contact: closed = mark (idle), opened for each space bit as a key is sent. A relay contact can drive the printer; the keyboard contact can drive a relay coil.
- **Code and speed:** 5-bit ITA2 code (with LETTERS / FIGURES shift characters), 50 baud, 1 start bit, 5 data bits, 1.5 stop bits.
- Prints received characters on a paper roll (the device window); sends typed keys on `TX`. Framing errors print garbage.

### 8.5 `TELETYPE` — era 4 text terminal with tape
A teletype in the style of the 1960s ASCII machines: keyboard, printer, tape reader and tape punch in one.

- **Pins:** current loop, same as the `TELEPRINTER`: receiving magnet `RX+`/`RX−` (load), sending contact `TXA`/`TXB`. The player's transistor circuit drives the magnet through a transistor and reads the contact with a pull-up, as real computer interfaces did.
- **Code and speed:** 8-bit characters (7-bit ASCII + an eighth bit), 110 baud, 1 start bit, 2 stop bits.
- **Tape reader:** when switched on (by hand, or by receiving `DC1` / stopped by `DC3`), sends the tape's rows on `TX`, as if typed.
- **Tape punch:** when switched on, punches every character the teletype receives on `RX` (and prints it) — this is how the player's computer saves programs to tape.
- **LINE / LOCAL switch:** in LOCAL, the teletype is disconnected from the machine: typing prints on the paper and, with the punch on, punches the tape. This is how people prepared program tapes offline (with the RUBOUT key punching all holes over a mistake).

### 8.6 `SERIALTERM` — era 5 CRT terminal
A video terminal at the end of a serial line. The most readable device for Claude.

- **Pins:** `RX` (into the terminal), `TX` (out of the terminal), optional `RTS`/`CTS`.
- **Line format:** asynchronous serial 8N1, idle high; baud rate set on the terminal (110 to 115200, in sim time). The player builds a UART circuit or bit-bangs it in software.
- Displays received characters (printable ASCII, CR, LF, BS, a small subset of escape codes listed in the datasheet); sends typed keys as bytes on `TX`.
- Framing errors (wrong baud rate, bad stop bit) show up as garbage characters, as on a real terminal.

### 8.7 `ASCIIKEYBOARD` — era 5 parallel keyboard
A keyboard of the 1970s home-computer kind: `D[7]` out (ASCII code), `STROBE` out (pulses when a key is pressed; data valid while high). No buffer: if the player's machine misses a strobe, the key is lost. Driven by the real keyboard while focused.

### 8.8 `MONITOR` — video signal display
A monitor that turns timed video signals into a picture. It has **no video memory**: the player must build a video circuit (counters, sync generation, a framebuffer, and later a character generator) or generate the signal in software.

- **Pins:** `VIDEO` (1-bit mono; `R`,`G`,`B` 2-bit variants later), `HSYNC`, `VSYNC`.
- **Modes** (chosen on the monitor; each fixes the timing the player must produce):

  | Mode | Era | Visible | Total (incl. blanking) | Refresh | Dot rate |
  |---|---|---|---|---|---|
  | LO | 5 | 64×48 | 80×60 | 60 Hz | 288 kHz |
  | MED | 5 | 128×96 | 160×120 | 60 Hz | 1.152 MHz |
  | HI | 6 | 256×192 | 320×240 | 60 Hz | 4.608 MHz |

  Exact sync pulse widths and porches are in the datasheet.
- **Sampling:** the monitor locks to `HSYNC`/`VSYNC` edges and samples `VIDEO` at its nominal dot rate, phase-locked to each line's sync (as an LCD's PLL does).
- **Wrong timing** looks like it does on a real monitor: no sync → "NO SIGNAL"; timing far out of spec → "OUT OF RANGE"; slightly off → rolling, tearing or skewed picture.
- The LO mode is chosen so a player-built video circuit can run in real time in fast mode; HI may need everything in tier 2 and a fast host.

### 8.9 `PS2KEYBOARD` — era 6 keyboard
Behaves like a PS/2 keyboard. The player's real keyboard drives it while the keyboard (or a monitor window) has focus.

- **Pins:** `KCLK`, `KDATA` — both **open-drain**, need pull-ups.
- **Protocol:** the keyboard generates the clock (~10–16.7 kHz) and sends 11-bit frames: start bit (0), 8 data bits LSB first, odd parity, stop bit (1). Data is valid on the falling edge of `KCLK`.
- **Scancodes:** set 2 — a make code on press, `F0` + code on release, `E0` prefix for extended keys; typematic repeat while held.
- **Host-to-keyboard** commands (set LEDs, reset, echo; ACK `FA`) supported by pulling `KCLK` low, as on real hardware — needed only if the player wants the Caps Lock LED to work.
- Real key events are queued and transmitted at the protocol's speed in sim time.

### 8.10 `SPIFLASH` — era 6 rewritable storage *(later)*
The game's EEPROM-family part (flash is a block-erase EEPROM). Persistent storage **the player's programs** read and write — e.g. their editor saving source that their assembler then reads. Not needed to keep work between sessions (save states do that, §10.3).

- **Pins:** `CS`, `SCK`, `MOSI`, `MISO` (SPI mode 0).
- **Commands:** a subset of real 25-series serial flash: `03` read, `02` page program (256 B), `20` sector erase (4 KB), `06` write enable, `05` read status (busy bit), `9F` read ID. Program/erase take realistic time (busy bit).
- Backed by an image file in the project (`flash/*.img`).

---

## 9. Programming the machine

The game is only parts, wires and devices. It has **no assembler, no loader, no debugger** and no knowledge of the player's ISA. The player sees what their machine is doing through wire colours, lamps, probes, the waveform viewer, and the devices they have written drivers for.

The intended path follows history. The game makes it possible but does not script it:

1. **Era 1 — programs on tape:** the machine reads instructions from punched tape one by one and executes them as they arrive (the program is not stored in memory). Data is set on toggle switches; results go to lamps or the teleprinter.
2. **Era 2 — stored programs:** program and data share memory (delay lines, then core). A small bootstrap sits in a diode-matrix ROM or is toggled in from the front panel, and reads the rest of the program from tape.
3. **Era 3 — front panels:** a front panel for deposit, examine and single-step; programs are toggled in word by word, or read from tape.
4. **Era 4 — minicomputer style:** a bootstrap loader toggled in by hand reads programs through the teletype's tape reader; the computer **punches programs back to tape** to keep them.
5. **Era 5 — monitor program:** a tiny program in a fuse PROM (programmed by the player's own machine, §7.2) reads hex from the keyboard or CRT terminal, writes memory, shows memory and jumps to an address. Drivers for the terminal, the keyboard and the video circuit are written in machine code.
6. **Era 6 — your own tools:** using the monitor, enter a text editor and an **assembler** for your own ISA, written in raw machine code. Later, store files in `SPIFLASH`. From then on you write assembly on the keyboard and your own computer assembles it. Optionally: rewrite the assembler in its own assembly language (self-hosting), then go further (a tiny language, a game…).

---

## 10. Files and formats

A project is a folder:

```
myproject/
  project.clack     # settings, mode (career / era mode), current era, milestones done,
                   # career state (money, staff, machines),
                   # top-level chip, timing model, tiers, realism settings, devices
  timing.cfg       # optional overrides of timing constants
  chips/*.chip     # one chip per file
  roms/*.romcells  # ROM contents, set only by clicking (§7.2)
  tapes/*.tape     # paper tapes, punched only by clicking or by devices (§8.2)
  flash/*.img      # SPIFLASH contents (§8.10)
  saves/*.state    # save states (§10.3)
  sheets/*.sheet   # coding sheets for operators, keypunch staff and clerks (§2.5)
  machines/*.machine # built machines: frozen snapshots of their designs (§2.5)
  office.layout    # career premises: furniture, desks, placed machines (§2.5)
  tests/*.test     # the player's own test benches
```

In M3, `project.clack` holds the settings implemented so far, one per line, after a version header:

```
# clackworks project v1
top ADDER            # the board
timing physical      # or unit
seed 1               # everything random during a run (bounce, jitter, power-on state)
hardware_seed 1      # this machine's manufacturing variation
```

A career project also has `career.clack`, the career's state, in the same style: `era`, `money` (cents), `clock` (office milliseconds), the next arrival and wage times, pages answered and answered wrongly, the random generator's state, then one line per item owned (`owned typewriter`), grant received (`grant relay_and`), member of staff (`staff 1 computer 42`, with pages done) and waiting page (`page 17 sum2 34 58`, the operands; the text and answer are recomputed). Machines are `machine ID NAME CHIP COST JOBS_DONE`, followed for a commissioned one by `JOB SHEET MS_PER_JOB`; an operator's staff line ends with the id of the machine they run. Pages a member of staff was holding are saved back on the stack, and staff restart by walking to it. Coding sheets are `sheets/NAME.sheet` and built machines' frozen designs `machines/NAME.machine` (the chip text of the machine's chip and every chip in it); a project whose career has a machine without its file doesn't open.

Each chip file holds exactly one chip and is named after it (`chips/ADDER.chip`). Saving writes every file (unchanged chips come out byte-identical, since the writer is canonical), then removes `.chip` and `.test` files of chips and tests that no longer exist; other files are left alone. Files are written to a temporary name and renamed into place, so a crash never leaves half a file.

### 10.1 Chip file examples

```
# clackworks chip v1
chip NAND2
  pin in  A  width 1 side left  at 0,2
  pin in  B  width 1 side left  at 0,6
  pin out Y  width 1 side right at 12,4

  part VDD  vdd1 at 6,0
  part GND  gnd1 at 6,10
  part PMOS p1   at 4,2  rot 1 w 1
  part PMOS p2   at 8,2  rot 1 w 1
  part NMOS n1   at 6,6  rot 1 w 1
  part NMOS n2   at 6,8  rot 1 w 1

  wire 0,2 2,2 2,6 5,6              # geometric wire (polyline)
  wire width 1 : 12,4 6,4 6,5
  net  nY = p1.B, p2.B, n1.A, Y     # abstract net (no geometry)
  net  nAB = n1.B, n2.A length 2    # explicit length override
end
```

```
# clackworks chip v1
chip RELAY_AND
  pin in  A  width 1 side left  at 0,2
  pin in  B  width 1 side left  at 0,10
  pin out Y  width 1 side right at 30,6

  part VDD   vdd1 at 10,0
  part GND   gnd1 at 4,14
  part RELAY ka   at 4,2   poles 1
  part RELAY kb   at 16,2  poles 1

  net a_coil = A, ka.C1
  net b_coil = B, kb.C1
  net coil_gnd = ka.C2, kb.C2, gnd1.P
  net chain0 = vdd1.P, ka.COM1
  net chain1 = ka.NO1, kb.COM1      # contacts in series = AND
  net out    = kb.NO1, Y
end
```

- Coordinates without units count steps of the chip's snapping pitch (§4.4); with units (`12.7mm`, `3.5um`) they are absolute. The writer always emits a canonical form.
- Instances of chips: `part chip:FULLADD u3 at 20,4 rot 0`.
- Instance-level overrides: `tier 1`, transistor width overrides for sizing experiments.
- `integrated yes` on a chip marks it as an IC (§5.5).
- The writer emits a canonical ordering, so diffs stay clean.

### 10.2 Test bench file example

```
test NAND2
inputs A B
outputs Y
settle 200            # ticks to wait after applying inputs
0 0 -> 1
0 1 -> 1
1 0 -> 1
1 1 -> 0
```

Sequential tests support `clock N` (advance N clock cycles), `wait T` (ticks, or with units: `wait 10ms`), `expect`, `set`, and don't-care `x`. Test benches back the era milestones (§2.2) and the regression tests.

Details (M3):
- Values: `0`, `1`, `x` (don't care, outputs only), `z` (release an input), and for buses a number in decimal, `0x` hex or `0b` binary.
- `settle T` sets the wait after each vector. Without it the bench waits until nothing changes; a circuit still changing after 10 s of simulated time fails the check (oscillators need an explicit `settle`).
- `clock CLK period 20ns` declares the clock input once; `clock N` then runs N cycles, high for half a period and low for the other half.
- `set PIN VALUE`, `wait T`, `expect PATH VALUE`: `expect` (and the `outputs` list) may name any instance path, not just pins, so a bench can look inside the chip.
- A name that is not a pin of the chip may be one of its parts: an input names a `SWITCH` or `BUTTON` (only `0` = off and `1` = on), an output a `LAMP` (`1` while lit). Grants test drawing boards this way (§2.5).
- The tested chip is opened on its own; its inputs start released and power comes on before the first step, so a bench also checks that the circuit powers up sensibly.

### 10.3 Save states

A **save state** freezes the entire running machine so the player can quit and resume exactly where they were, or keep checkpoints before risky experiments — like save states in an emulator. The simulated machine is unaware of it.

**Contents:**
- design identity (hash of all chip files) and the elaborated tier layout;
- sim time, every node value and driven/charge flag, every pending event (queue contents, inertial-delay generations), clock phases, relay armature positions and bounce state;
- state of compiled tier-1/2 regions (mapped back to node values);
- scaled memory contents, core states, delay-line contents in flight;
- device state: tapes and their positions in readers/punches, teleprinter/teletype paper and line state, keyboard queues and protocol state, monitor sync state and current picture, serial terminal screen and line state, switch/button positions, flash contents (copied, so loading a state restores them to match);
- waveform viewer traces;
- a small PNG thumbnail of the board or main display for the slot list.

**Behaviour:**
- Saving pauses at a tick boundary, snapshots, and resumes; it must be fast enough to feel instant for a CPU-sized design (target < 100 ms).
- **Slots:** named saves plus quicksave/quickload (F5 / F9). **Autosave** on exit and every few minutes (configurable, rotating).
- Opening a project offers to resume the latest autosave.
- In career mode a save state also holds the career state (money, staff, built machines, the office). Loading an earlier one is allowed: scum-saving is fine (§2.5).
- **Determinism:** loading a state and applying the same inputs at the same sim times gives bit-identical results.
- **Design changed since saving:** node values are stored by instance path, so loading still works best-effort. Matching nodes keep their values; new or renamed ones start as `X`; the player gets a warning listing what didn't match.

**Format:** binary for size, with a versioned header (magic, format version, design hash), compressed (vendored miniz). Documented in `docs/state-format.md`. Older format versions must keep loading or fail with a clear message.

**Later:** a **rewind** buffer (periodic in-memory snapshots plus an input log), letting the player step backwards in time to see how a circuit got into a bad state.

---

## 11. Headless protocol (JSON Lines)

One JSON object per line. Request: `{"id": 1, "cmd": "sim.run", "args": {...}}`. Response: `{"id": 1, "ok": true, "result": {...}}` or `{"id": 1, "ok": false, "error": {"code": "...", "message": "...", "where": "..."}}`. Asynchronous notifications (short circuit, text printed on a teleprinter/terminal, monitor frame completed, milestone completed) are sent as `{"event": "...", ...}`.

Command groups (non-exhaustive; every GUI action maps to one):

- **project**: `open`, `new` (mode, starting era), `save` (optionally to a new folder), `info`, `settings.get/set`. A session starts with an empty project that lives in memory until saved.
- **era**: `status` (current era, unlocked parts and devices, milestones with progress), `milestone.check` (submit a chip or the board for a milestone), `notes` (historical notes unlocked so far)
- **career** (in M3b: `start`, `status`, `advance`, `events`, `jobs.list`, `job.answer`, `shop.list`, `shop.buy`, `staff.list`, `staff.hire`, `staff.fire`, `grants.list`, `grant.submit`, `sheet.list/read/write/delete`, `machine.build`, `machine.list`, `machine.commission`; money comes as a number of dollars plus text, `"money": 12.5, "money_text": "$12.50"`): `start` (make the open project a career), `advance` (run the office for a time, whole milliseconds), `events` (since a sequence number), `status` (money, reputation, staff, machines, earnings rate), `jobs.list`, `job.answer` (era 0: submit an answer written by hand), `contract.accept`, `grants.list` / `grant.submit` (run a grant's test bench on a chip), `shop.list` / `shop.buy` / `shop.sell`, `staff.hire` / `staff.fire` / `staff.assign` (role: computer, keypunch, operator, clerk), `sheet.read` / `sheet.write`, `premises.list` / `premises.rent`, `machine.build` (buy the parts for a design), `machine.upgrade` (to a newer version of its design; pays only for added parts), `machine.copy` (full price), `machine.commission` (measure throughput and accuracy), `office.layout` / `office.place` / `office.move` (arrange the premises), `ledger` (income and costs)
- **chip**: `list`, `read` (returns `.chip` text), `write` (replace from `.chip` text — the most convenient way for an agent to build), `new`, `delete`, `rename`
- **edit** (in M3b: `connect`, `part.place` (kind, grid position, optional name, poles and rotation; in a career, only parts of the current era), `part.move` (re-routes the wires that ended on its pins, or leaves them with `reroute: false`), `part.delete` (with its wires, unless `keep_wires`, and net endpoints), `part.rename` (net endpoints follow), `wire.draw` (a hand-drawn path, §4.3), `wire.erase` (rub out one square), `wire.delete`): `part.place/move/delete/set`, `wire.add/delete`, `net.add/delete`, `connect` (auto-route pin to pin), `undo`, `redo`
- **inspect**: `nets`, `parts`, `diagnostics` (shorts, fights, weak levels, floating inputs, unconnected pins, era-illegal parts), `render` (PNG of a chip's schematic, optionally with live values)
- **power**: `on`, `off`, `cycle` (the board's power switch; there is no reset command)
- **sim**: `open` (put a chip on the bench), `close`, `step` (ticks), `run` (a time, or until settled; later cycles and wall-clock limits), `pause`, `tier.set`, `mode.set` (detailed/accurate/fast), `status`
- **probe**: `read` (net or bus, by instance path — the equivalent of looking at wire colours), `trace.start/stop` (waveforms as compact JSON or VCD), `pins.set` (drive the input pins of a chip opened on its own, as test benches do; not available on the top-level board, where inputs come only from devices)
- **timing**: `report` (critical path with instance paths, max frequency, violations), `net` (delay and load of one net)
- **memory**: `roles.set`, `verify` (run the memory test, return results and measured timing), `read` (read-only view of scaled memory cells, like zooming in in the GUI). There is no command to write RAM. `rom.toggle` flips **one** ROM cell, the protocol equivalent of a click; there is no bulk or paste variant.
- **tape**: `new`, `read` (view a tape's holes, like looking at it), `toggle` (one hole, the equivalent of a click), `loop` / `cut` (glue the ends together or cut them apart), `insert` / `remove` (put a tape into or take it out of a device)
- **library**: `list`, `add`, `use`, `update` (chips and patterns, §4.2); `edit.array` places arrays
- **state**: `save`, `load`, `list`, `delete` (save states; an agent can checkpoint before experiments and roll back)
- **devices** — only what a person could do from outside the devices: `view` (lamps, switches and buttons so far; later nixies, LEDs, 7-seg), `printer.read` (teleprinter/teletype paper), `monitor.read` (`format`: `text` → rows of `#`/`.`; `png` → base64; plus status such as NO SIGNAL), `keyboard.type` (string), `keyboard.key` (named key, down/up), `serial.read` (terminal screen text), `serial.type`, `teletype.reader` / `teletype.punch` (switch on/off), `teletype.mode` (LINE / LOCAL), `perforator.mode` (ITA2 / row), `perforator.type` (characters, or rows of holes in row mode, key by key at mechanical speed), `switch.set`, `button.press`, `sequence` (a batch of device actions with delays, e.g. toggling a program in through a front panel)
- **test**: `run` (a saved bench by name, or bench text → per-check results), `list`, `read`, `write`, `delete` (the project's `tests/*.test`)

**The bench (M3).** The simulation a session looks at is one chip on the bench: `sim.open` elaborates a chip (by default the top chip) and builds its simulator with the power off; `power.on` starts it from 0 V; `sim.step` / `sim.run` advance time; `probe.read` reads values. The bench keeps the design as it was when opened: after edits, `sim.status` reports it as `stale` until it is opened again. `probe.pins.set` drives a chip opened on its own; on the top chip (the board) it is refused. Commands that change the design return what they changed and, for `chip.write`, each chip's diagnostics, so an agent sees its mistakes immediately. In a career, `chip.write` also says whether each chip is era-legal (`era_legal`, and `first_illegal_part` when not).

**Values in results.** One bit is `0`, `1` or `"x"`. A bus is a number when every bit is known (and it fits in 53 bits), otherwise a bit string such as `"0b1x01"`; bus results also give `bits`. Times are given in ticks and as text (`"time": 1345, "time_text": "1.345ns"`).

**Error codes** (stable; `where` points at the argument, file line or instance path): `parse_error`, `invalid_request`, `line_too_long`, `unknown_command`, `invalid_args`, `not_found`, `already_exists`, `syntax_error` (chip, test or project text; `where` is `text:LINE` or `FILE:LINE`), `io_error`, `no_project_path`, `no_simulation`, `design_errors`, `not_allowed`, `route_failed`, `test_error` (a bench that couldn't run, as opposed to one that failed), `internal_error`. Career commands add `no_career` and the career's own refusals: `empty_stack`, `bad_answer`, `not_enough_money`, `already_owned`, `not_available` (not in this era yet), `already_paid`, `not_era_legal`, `test_failed`, `bad_sheet` (`where` names the sheet and line when it can), `commission_failed`.

Coordinates use the same physical units as the files (§4.4). Instance paths look like `top/cpu/alu/add3/Y`.

---

## 12. MCP server

- `clackworks --mcp [project]` speaks MCP over stdio (JSON-RPC), implemented in C with cJSON in the same binary (check the current MCP specification version when implementing).
- `clackworks --mcp --attach <port>` connects to a running GUI started with `--listen <port>`, so the user watches (and plays along) while Claude acts.
- Tools are coarse-grained wrappers around protocol groups, for example:
  `clack_project`, `clack_era`, `clack_career`, `clack_chip_read`, `clack_chip_write`, `clack_edit`, `clack_inspect`, `clack_render`, `clack_sim`, `clack_probe`, `clack_timing`, `clack_memory`, `clack_tape`, `clack_state`, `clack_devices`, `clack_monitor` (returns an MCP **image** for PNG, or text), `clack_keyboard`, `clack_serial`, `clack_test`.
- Claude plays by the same rules as the player: no loading memory, no debugger, era-legal parts only. Programs go in through the player's front panel, ROM cells toggled one by one, tapes punched by hand or typed on the perforator or teletype, or the player's own monitor program.
- Tool descriptions should include short format references (chip file syntax, current era's parts, device datasheet summaries), so an agent can build without reading the docs first.
- Long runs are bounded: `clack_sim run` takes limits (cycles, ticks, wall-clock ms) and returns status plus any events.

---

## 13. GUI (SDL3)

### 13.1 Technology
- SDL3 for window, input, rendering (SDL_Renderer), audio, file dialogs.
- A small C immediate-mode UI library for panels (Nuklear or microui; pick during M9). Custom-drawn canvas.
- **M3b state:** the slice's GUI (`gui/`) uses SDL_Renderer with SDL's built-in 8×8 debug font and a few hand-written immediate-mode widgets, on the main thread; no UI library, TrueType font, vector zoom or worker thread yet. Every action goes through `clack_command_run`, the same entry point as the protocol; the GUI reads the session's model only to draw it. It has the desk (stack, page with digit boxes, outbox, typewriter, office with staff walking, hiring, shop), the drawing board (a grid of squares; palette filtered by era; place, move and delete parts; wires drawn by dragging square by square and rubbed out the same way, with junction dots, crossing bridges and loose-end rings; live wire colours by value, relay clicks, switches and buttons worked by clicking, a power toggle, switches kept across edits, the selected part renamed from the toolbar or with F2), grants (brief, hints one by one, submit a chip) and machines (build the board, coding sheet editor, commission with a job, the selected machine's frozen design shown read-only on the same grid). Debug options, not in `--help`: `--frames N`, `--screenshot FILE`, `--screen NAME`, `--size WxH`, and `--run FILE`, protocol lines run before the first frame plus scripted input at given frames (`@30 click X Y`, `@31 type 11`, `@32 key Return`, `@40 shot FILE`). CI runs the GUI offscreen through every screen that way (`gui.smoke`). SDL3 comes from the system or is fetched and built statically (`CLACK_GUI=OFF` builds the headless binary only).
- Text: stb_truetype or SDL_ttf with a bundled font; bitmap fonts for device displays and the teleprinter.
- **Vector graphics:** the zoom range (§4.4) rules out fixed-size bitmaps, so all graphics are vectors rendered at the current zoom (`SDL_RenderGeometry`, cached rasterisations). All art is **drawn by code** (one drawing function per part and device, with per-era palettes and styles): no image files to author or license, and every part stays sharp at any zoom. Sounds are synthesized by code (relay clicks, teleprinter clatter, tape mechanisms, tube hum, the power switch). Fonts are bundled under an open licence.
- **Precision:** world coordinates are `int64` nm; the camera uses doubles and everything is drawn relative to the camera, so there is no jitter at extreme zoom.
- The simulation runs on a **worker thread** with a per-frame time budget; the UI reads a snapshot of node values / framebuffers and sends commands through a lock-free queue. The UI stays at 60 fps regardless of sim load.

### 13.2 Editor canvas
- **Top-down view at real scale.** Parts are drawn as seen from above: relays with their coil and contacts, tubes as glowing circles, transistor cans, chip packages and, zoomed in, the die with its transistors and wiring. There is no separate schematic view.
- **Deep zoom:** smooth zoom over about seven orders of magnitude (a whole room-sized relay machine down to single transistors on a die), zoom-to-selection, a minimap, and a **scale bar** that always shows the current scale (5 cm, 1 mm, 10 µm…).
- **Level of detail:** parts too small to see at the current zoom are drawn as aggregates (a die appears as a patterned rectangle, a core plane as a mesh) and culled efficiently, so a view with thousands of tiny parts stays fast.
- **Size moments:** era unlocks show the new part next to the old ones at true scale.
- Part palette (only unlocked parts in career mode); place, rotate, mirror, move, multi-select, copy/paste, undo/redo; snapping per §4.4.
- Wires drawn by hand square by square (§4.3), junction dots, bridges where wires cross, rings on loose ends, bus width display; dashed ratsnest lines (across and down) for abstract nets.
- Double-click an instance to zoom into it; breadcrumbs to go back up (live values remain visible inside instances).
- **Live values:** wires coloured by state (0 dim, 1 bright, floating grey, `X`/short red, flashing on a short). Buses show hex values. Relays visibly move, tubes glow, lamps light.
- **Timing overlay:** colour wires by delay; highlight the critical path.
- ROM cell grid view and tape editor (click to set bits / punch holes).

### 13.3 Era look and sound
- Each era has its own visual style for parts, boards and panels (relay racks and brass, tube chassis, circuit boards, chip packages and dies).
- **Sounds** (synthesized, §13.1): relay clicks (a relay machine computing is audible, as the real ones were), teleprinter and teletype clatter, tape reader and punch, tube hum. Volume settings; sound events are rate-limited so a thousand relays don't overload audio.
- **Era unlock screen** with the historical note.

### 13.4 Panels and windows
- Era panel: milestones and contracts with their briefs and optional hints, progress, historical notes.
- **Career views:** the office seen from above (the stack of order pages, staff walking to it and working at their desks with "+$" pop-ups, the outbox), the desk (scratch pad, answer forms with digit boxes for mouse handwriting and the recognised reading under each box, the practice sheet, the typewriter and desk calculator), the job board, the shop, staff, machines with their commissioning results, and a ledger of income and costs.
- Power switch for the board (with a satisfying clunk).
- Save/load menu with slot thumbnails; quicksave F5 / quickload F9.
- Simulation controls: run/pause, step tick, step clock, speed, mode (Detailed/Accurate/Fast), sim time and effective clock rate.
- Waveform viewer for traced signals.
- Device datasheets.
- Diagnostics list (shorts, fights, weak levels, floating inputs) — click to jump to location.
- Device windows: teleprinter and teletype paper, tape readers and punches, monitors, serial terminals, lamp/nixie/LED/7-seg panels. A focused keyboard-bearing device window receives real key presses.
- Test bench runner.
- **Realism settings:** contact bounce, diode level drop, leakage; optional extras off by default: tube failures (tubes occasionally burn out and must be found and replaced by clicking), relay wear, and a power and heat readout (informational).

### 13.5 Accessibility, languages and onboarding
- **Colour-blind safe:** wire states are never shown by colour alone (0/1/floating/`X` also differ in brightness, line style or pattern), with alternative palettes in the settings.
- UI scale and text size, reduced motion (no camera easing, no floating "+$" animations), key remapping, and the typing-instead-of-drawing option (§2.5).
- **Languages:** every piece of game text (UI, briefs, hints, notes, datasheets, job texts) lives in string files, never in code. English and French from the start; others can be added by the community.
- **Editor onboarding:** the first visit to the drawing board shows a few short interactive tips (placing a part, drawing a wire, zooming, running the simulation, probing a wire). They teach the controls only, never circuits.

---

## 14. Milestones (implementation)

Each milestone ends with automated tests passing. The headless protocol comes first, so every feature is testable (and playable by Claude) before the GUI exists.

- **M0 — Skeleton** (done). CMake, `core/` + `api/` + `clackworks --headless` with JSON Lines, cJSON vendored, unit-test runner, CI-friendly build on Linux/macOS/Windows.
- **M1 — Tier 0 logic** (done). All element kinds (resistors, diodes, triodes, NMOS, PMOS, relay contacts and coils), loads (resistive, energised by their share of the supply, with hysteresis, §5.4), resistance-based resolution, `X`, fights, shorts, power on/off with random initial state, event queue, `unit` timing. Tests: relay AND/OR/NOT and self-holding relay; diode AND/OR; triode inverter; NMOS-with-pull-up and CMOS gates; SR latch, D latch, master-slave flip-flop.
- **M2 — Physical timing** (done). RC model, path resistance, wire length, transistor width, inertial delay; manufacturing variation (mismatch and jitter); relay mechanical timing and bounce; diode level drop; all delay arithmetic in integer or fixed point. (The hierarchical timing wheel moves to M5, where the benchmarks show whether the binary heap is a bottleneck.) Tests: MOS and tube **ring oscillators** scale with stage count and load; a relay buzzer oscillates at the expected rate; fan-out slows a gate; series NAND pull-down is slower than an inverter; wider transistors and longer wires behave as expected; mismatch decides how latches power up and resolves a latch released from S = R = 1, which oscillates forever with perfectly identical parts; contact bounce; break-before-make; the diode level drop, and two-level diode logic.
- **M3 — Hierarchy and files** (done). `.chip` read/write (canonical), chip instances, elaboration with instance paths, abstract nets, router, diagnostics, test benches; project folders; protocol commands `project.*`, `chip.*`, `edit.connect`, `inspect.diagnostics/nets/parts`, `sim.*`, `power.*`, `probe.read`, `probe.pins.set`, `test.*`. Tests: canonical round trips and parse errors; connectivity rules (T-junctions, crossings, wires to pins), buses and SPLIT, nested instances, every diagnostic; a D flip-flop built from latches built from gates, tested with a clocked bench; routing around parts and across wires; project save/load; golden protocol sessions.
- **M3b — First playable (vertical slice).** A minimal SDL3 GUI and a thin slice of the career, to playtest the core loop (sell work → buy parts → build → the machine earns) and the feel of building with relays before investing in everything else. Contents: the era-0 desk with the stack of orders, typed answers (handwriting comes in M8c), the typewriter, one human computer, money; then a drawing board with era 1's relays, switches, buttons and lamps, live wire colours and relay clicks; a few era-1 grants (relay gates, a self-holding relay, a half adder) checked by test benches; and a first paying job: an operator running the player's front-panel relay adder from a minimal coding sheet. Economy numbers are placeholders. Built on the real core and command layer, not throwaway code; M8c and M9 grow it into the full game. Progress: `SWITCH` and `BUTTON` parts with `devices.*` commands (done); the career core with orders, answers, the typewriter, human computers, wages, the shop, grants and `career.clack` (done); machines, coding sheets, commissioning and operators (done); the SDL3 GUI with the desk, drawing board, grants and machines screens, `edit.part.*` and `edit.wire.*` (hand-drawn wires on a grid of squares), grant benches that work the board's switches and read its lamps, and an offscreen GUI smoke test (done). Next: playtesting the loop and tuning; the economy numbers are still placeholders.
- **M4 — Tier 1.** CCC partition, exhaustive extraction, rise/fall delays, gate-level event sim, mixed mode, equivalence tests against tier 0.
- **M5 — Performance checkpoint (go/no-go).** Build a reference 8-bit transistor CPU entirely from `.chip` text files (with a test program; test code may preload memory through the core API — a test-harness-only function never exposed in the game or the protocol). Measure tiers 0 and 1. Implement tier 2 + STA, measure again. Replace the binary-heap event queue with a hierarchical timing wheel if profiling shows the queue matters. Compare with targets; adjust the tier-2 design if needed **before** going further. Also check that a reference relay machine runs comfortably in real time.
- **M6 — Library, memory and special parts.** Personal library of chips and patterns, array placement; memory pin roles, verification and timing measurement, scaled memories with physical timing scaling, ROM cell grid (diode and transistor), fuse PROM programmed by a circuit, read-only cell viewing; `DELAYLINE` and `CORE`. Tests: a 16×8 transistor RAM verifies and a 64 KB scaled instance behaves identically on the same access patterns; a recirculating delay-line memory keeps its bits; a 4×4 core plane reads and restores.
- **M7 — Devices (headless).** All devices of §8 (including the key perforator and teletype local mode) except `SPIFLASH` and `SPEAKER`, tapes and the tape commands, datasheets — all usable through the protocol. Reference test designs: a relay machine printing on the teleprinter; a tape-reader loader; a UART that echoes serial input; a PS/2 receiver showing scancodes on LEDs; a video circuit drawing a test pattern on the monitor in LO mode in real time (fast mode).
- **M7b — Save states.** Full snapshots, slots, quicksave, autosave, best-effort loading after design edits. Tests: save mid-program, load, continue → identical output to an uninterrupted run.
- **M8 — MCP.** `--mcp`, tool set, image output for displays, attach to `--listen`. Claude can build and play end-to-end.
- **M8b — Eras.** Era data files, era mode (including "all eras"), unlocking, era-legality checks, milestone checks (test bench and device milestones), milestone briefs and hints, integrated chips and process constants per era, historical notes (fact-checked).
- **M8c — Career (headless).** Job types and generators with reference answers (including the era-0 difficulty ramp from `1+1` upwards), the handwriting recognizer with calibration templates (unit-tested on recorded strokes), money, shop and part prices, staff and their roles (including operators running front panels), grants (with efficiency bonuses), the coding-sheet language, built machines as frozen snapshots (upgrade, copy), the office layer, premises and rent, the calendar, commissioning and earnings, contracts as milestones. Tests: a scripted career from pen and paper to a commissioned relay machine.
- **M9 — Full GUI.** Grows the M3b GUI: career views (office with staff, desk, job board, shop, staff, premises, ledger), accessibility options, string files with English and French, editor onboarding tips, canvas editing, live values and part animations, sim controls, device windows with keyboard capture, era looks and sounds, panels.
- **M10 — Polish.** `SPIFLASH`, `SPEAKER`, `CAP`/DRAM (§7.3), optional historical memories (Williams tube, magnetic drum), colour monitor variants, tube failures and relay wear, power/heat readout, rewind buffer, waveforms, timing overlay, Emscripten build, examples and docs.

---

## 15. Testing and quality

- Unit tests for every core module (resolver, queue, timing, relays, special parts, extraction, memory, tapes, save states, era rules, file round-trips).
- Circuit tests in `tests/circuits/` as projects + test benches, covering every era.
- Mandatory tier-equivalence tests (§6.5).
- Performance benchmarks in `tests/perf/`, reporting events/s and effective clock rate for the reference CPU in each tier; tracked over time.
- Fuzzing for file parsers and the protocol (malformed input must never crash).
- Compiler warnings at max (`-Wall -Wextra -Wpedantic`, `/W4`), sanitizers (ASan/UBSan) in debug builds.
- Code style: small, readable modules with comments explaining the *why*; the user will read the code to learn from it.

---

## 16. Open questions

- **Milestone content and balance**, the **career economy** (pay, prices, wages, running costs, pacing between eras) and which realism options are on by default in career mode: to be settled by playtesting.
- **Tier 2 details** after the M5 measurements (bit-parallel evaluation, multiple clock domains).
- **The late game:** what jobs in eras 5–6 need a monitor, a keyboard or an assembler, so the endgame (your own tools) is tied to the career; and what "finishing" the game looks like (an end state, credits).
- **Time and pacing** (§2.5): the one-clock proposal, human speeds, how jobs grow per era. The goal is fun; settle by playtesting, starting with M3b.
- **The load model** (§5.4): validate the voltage-share thresholds and hysteresis against classic relay circuits (self-holding relays, series coils, sneak paths) in M1–M2. If it fails, the fallback is solving each group's node voltages exactly (groups are small, but diodes and triodes make it iterative, and it drifts toward analog simulation).
- **Coding-sheet language** (§2.5): its exact syntax and what it can express.
- **Punched-card tabulators** as an optional bridge between era 0 and era 1: they were the real business computing of the 1930s, programmed by wiring plugboards. Attractive, but needs many new devices.

Decided (kept here for the record): the name is Clackworks; grants pay for first-time components, checked on the drawing board, only for chips designed in the current career; everything is shown top-down at real physical scale; all art is vector graphics drawn by code; interrupts are player-built; transistor width is hidden until era 5 or an advanced option; one transistor model for all eras, with the Williams tube and magnetic drum as optional later parts; colour monitors later; graphics and sounds generated by code; DRAM via the middle-value approach in §7.3; the audience is programmers and engineering students; integrated circuits are an era of their own (six eras plus era 0); programmable ROM arrives in era 5 as a fuse PROM the player's own machine programs; there are no "programmer" staff; built machines are frozen snapshots (upgrades pay for added parts, copies pay full price); scum-saving is allowed; the office is a non-electrical layer above the machine designs; the library holds chips and patterns; reference designs load only in debug mode; simulation arithmetic is integer or fixed point.

---

## 17. Appendix: historical note ideas

Candidates for milestone and era notes. Each must be fact-checked against good sources before it ships; dates and figures here are from memory.

- **Prologue:** Pascal's and Leibniz's calculators (1600s); Jacquard's loom programmed by punched cards (1804), the cards cut by hand from patterns drawn on squared paper; Babbage's Analytical Engine design (1830s) and Ada Lovelace's program for it (1843); Baudot's telegraph code (1870s), which gave its name to the "baud"; Hollerith's census tabulators (1890), reportedly inspired by train conductors punching tickets, and the company that became IBM; Kelvin's tide predictors and Bush's differential analyzer (1931); Turing's 1936 paper.
- **Era 1:** Stibitz's relay adder on his kitchen table (1937, the "Model K"); Zuse's Z1 (1938, sliding metal plates) and Z3 (1941, relays, programs punched on old 35 mm film, used for aircraft wing calculations, destroyed in a 1943 bombing raid); Stibitz's 1940 demonstration of the Complex Number Calculator by teletype over a telephone line — the first remote computing; the Harvard Mark I (1944), its tape loops glued end to end to repeat calculations, Grace Hopper among its first programmers, Manhattan Project calculations; the Mark I's constants set by hand on banks of dial switches; the moth found in a relay of the Harvard Mark II in 1947 and taped into the logbook as the "first actual case of bug being found"; ITA2 and the LETTERS/FIGURES shift.
- **Era 2:** Colossus (1943–44, code breaking); ENIAC (1945) and its many thousands of tubes, with burnt-out tubes replaced constantly; mercury delay-line memory; EDSAC (1949) printing a table of squares as its first program, its bootstrap ("initial orders") hard-wired on telephone stepping switches; Whirlwind and magnetic core memory (early 1950s); diode-matrix ROMs.
- **Era 3:** the transistor (Bell Labs, 1947); early transistor computers (TX-0, 1956) and front panels with rows of lamps and switches.
- **Era 4:** the integrated circuit (Kilby and Noyce, 1958–59) and its spread through the 1960s; minicomputers with front panels and paper tape; ASCII (1963) and the Teletype Model 33; why text files end lines with CR + LF; why ASCII DEL is all ones (punching over mistakes on tape); "tty".
- **Era 5:** the first commercial DRAM (Intel 1103, 1970); the first microprocessor (Intel 4004, 1971); programmable ROM (the PROM, invented in 1956 for military use; fusible-link PROMs sold from around 1970; Intel's UV-erasable EPROM, 1971); CRT terminals; home computer kits and monitor programs in ROM; CMOS.
- **Era 6:** home and personal computers of the 1980s; the PS/2 keyboard (1987); self-hosting tools and the bootstrapping of compilers.

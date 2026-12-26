[< All Decisions](../DECISIONS.md)

# Signals During a Drain: Design Rationale

Two cases had no clear answer. In the first one, §4.4.2 said that a second signal ends the process "at once", and §4.4.8 gave a limited child SIGTERM and its `grace` when the program ends:

```
SIGTERM at t=0: the drain starts. SIGTERM at t=1. A limited child with a grace of 30 s ignores SIGTERM.
Does the process end at t=1, or at t=31?
```

In the second one, `stop_on` started the drain, and no text said what the first SIGTERM does.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the spec must say anything.

#### Phase A: Independent proposals

All six gave the same answer to the second case. In the first case five asked for SIGKILL at the second signal, and PLT asked for SIGTERM and the `grace`, with SIGKILL at a third signal. DevOps alone asked for a stderr line at the second signal. For a signal that comes after `serve` returns, DevOps counted it as the second one, and Minimalism and PLT ended the count when `serve` returns.

- **DevOps:** "The first SIGTERM or SIGINT that the runtime holds means "finish". The next one means "now"."
- **DevOps:** "The next step of that operator is `kill -9`. On Linux that leaves the descendants of the child alive, so a slow end gives the result that 4.4.8 wants to prevent."
- **Minimalism:** "Without a server, signal 1 asks and signal 2 kills (4.4.8). With this answer a server does the same. The operator learns one thing: twice means now."
- **Minimalism:** "A limited child that would end on SIGTERM also gets SIGKILL. This is the real cost: it loses its own cleanup."

Rejected in the proposals: SIGTERM to the children when the drain starts (Minimalism: "it breaks the request that the drain protects"), a short fixed grace (DevOps: "It is a third number to know, and a child that needs 30 s is not helped"), and a first signal that ends a `stop_on` drain (DevOps: "It drops requests in a normal deployment").

#### Phase C: Vote

- **Q0: Must the spec say something? (6-0, yes, for both cases)**
  - **Systems:** "Case 1 has two texts with two end times, and case 2 has no text."
  - **Web/Scripting:** "In case 1 two texts give two answers, and in case 2 the operator sees nothing."
  - **PLT:** "In case 1 two texts apply and give t=1 or t=31. In case 2 no text says what t=1 does."
  - **DevOps:** "Two texts give two ends for case 1 (t=1 or t=31), and an operator script depends on which one is true."
  - **AI/ML:** "In case 2 a signal with no effect and no line looks like a lost signal."
  - **Minimalism:** "Case 1 has two texts that differ by up to the `grace` of a child, and in case 2 the text is silent on a signal that the server takes and drops."
- **Q1: The second signal, with a limited child alive (6-0, SIGKILL to its group, no `grace`)**
  - **Systems:** "The stderr line at t=0 says that a second signal ends the process, and with B that can be 30 s later."
  - **Web/Scripting:** "A program with no server does the same already at the second Ctrl-C, and the polite end is still there after one signal."
  - **PLT** (left its own proposal): "4.4.8 gives its purpose in plain words: a `grace` of 30 seconds does not hold the program after a user types Ctrl-C twice. My option breaks that only because a server runs."
  - **DevOps:** "The open requests get no grace at the second signal, so a child must not get more care than they do."
  - **AI/ML:** ""The first signal drains, the second ends everything now" is one sentence, and it is what the start line on stderr promises."
  - **Minimalism:** "B has three levels, and "at once" would mean up to 30 s."
- **Q2: The first signal in a drain that `stop_on` started (6-0, the drain goes on, one stderr line, and the next signal ends the process)**
  - **Systems:** "One stop signal from systemd just after `stop.close()` must not cut open requests, and a person who sends it must see that it arrived."
  - **Web/Scripting:** "The line tells a user at the keyboard that the signal arrived, so that nobody types it again by mistake."
  - **PLT:** "One count for the process also keeps two servers apart: the stop of one does not take away the drain of the other."
  - **DevOps:** "The process manager does not know that `stop_on` started a drain; its one normal SIGTERM must not drop requests."
  - **AI/ML:** "A process manager sends one SIGTERM and means "drain", so that signal must not cut requests."
  - **Minimalism:** "The sender of the signal at t=1 asked once, so open requests must not be lost, and the one line shows that the signal arrived."
- **Q3: A stderr line at the second signal (4-2, no line)**
  - **Systems:** "The process must end now, and a write to stderr can block when the reader of the pipe is stuck."
  - **Web/Scripting:** "The start line, or the line of Q2, told the user what the second signal does, and the exit code gives the signal."
  - **PLT:** *(dissent)* "With 1A this signal drops requests and kills children with no notice, and it is the one step that nobody can see later."
  - **DevOps:** *(dissent)* "Dropped requests and a killed child are what a person looks for in the log after an incident, and exit code 143 does not tell them: a process with no server gives it too."
  - **AI/ML:** "A log with a start line and no end line shows that the drain was cut."
  - **Minimalism:** "The first line said what a second signal does, and the exit code shows that it did it."
- **Q4: A signal after `serve` has returned, while the cleanup in `main` runs (5-1, it is the second signal)**
  - **Systems:** "An operator counts signals and cannot see when `serve` returns, so the promise "a second signal ends the process" must hold until the process ends."
  - **Web/Scripting:** "With B the same two key presses give two results, and the difference is a moment inside `main`."
  - **PLT** (left its own proposal): "With A, "the second signal ends it at once" has no exception."
  - **DevOps:** "With B a program with a limited child and a slow cleanup needs a third signal."
  - **AI/ML:** "With A the sentence of Q1 stays true for the whole stop."
  - **Minimalism:** *(dissent)* "The count belongs to the time in which `serve` holds the signals. When `serve` returns, the default action is back, as 4.4.2 says today; no state from the server stays behind."

All six raised one more case under Q4: a program that goes on after the drain. It got a second ballot.

- **Q5: The program calls `serve` again (6-0, the first signal to the new server starts a drain)**
  - **Systems:** "The new server holds the signals again and will print its own line, "a second signal ends the process", so its first signal must drain."
  - **Web/Scripting:** "The new server prints its own start line, which says that the first signal starts a drain; the program must do what its last line says."
  - **PLT:** "The count may start again only when no other server runs. If it starts again while server X still drains, the start of server Y takes away the meaning of the second signal for X."
  - **DevOps:** "B drops requests in a normal deployment, which is the result that we refused in Q2."
  - **AI/ML:** "If a second server starts while a drain runs, the count stays."
  - **Minimalism:** "A new server prints a new promise ("a second SIGTERM or SIGINT ends the process"), and B breaks it at the first signal."
- **Q6: The program works on for an hour and calls no `serve` (5-1, the next signal is still the second one)**
  - **Systems:** "The runtime cannot tell a slow cleanup from an hour of new work, and a time limit is one more number that nobody can see."
  - **Web/Scripting:** "A program that works for an hour after its server got a stop signal is rare, and it was asked to stop an hour ago."
  - **PLT:** "The signal asked the program to stop, and the program has not stopped, so the next signal is the second one."
  - **DevOps:** "An hour of work after a drain is rare, and a slow cleanup is common."
  - **AI/ML:** "The program had a signal to end and has not started a new server, so it is still in the same stop, after five seconds or after an hour."
  - **Minimalism:** *(dissent)* "One rule answers Q4, Q5 and Q6: the count lives while a server runs, and it is over when the last `serve` returns."

A reader of the draft found two edges that these results did not decide. They got a third ballot.

- **Q7: The exit code of a second signal after `main` has returned (6-0, the code of the program)**
  - **Systems:** "The code is fixed when the exit starts: by the return of `main`, by `exit(n)`, or by the signal that starts it."
  - **Web/Scripting:** "4.4.8 already says this for a program with no server, and a server in its past must not change it."
  - **PLT:** "With no limited child the program ends at t=5 with 0, so a slow child must not turn a good result into a failure."
  - **DevOps:** "A CI job or a service manager that reads 143 would report a failed stop for a stop in which the program lost nothing."
  - **AI/ML:** "143 says that a signal cut the program, and here `main` had finished and returned `Ok(())`."
  - **Minimalism:** "no work of the program is lost, so 143 would report a failure that did not happen."
- **Q8: A new `serve` that cannot open its port (6-0, the count stays)**
  - **Systems:** "A `serve` that has no open port took no request and printed no drain line, so there is nothing for a new first signal to drain."
  - **Web/Scripting:** "No server started and no new start line was printed, so the last promise that the user saw is still the one of the first server"
  - **PLT:** "The reason to count again is that a new server has requests to drain."
  - **DevOps:** "a signal that comes while `serve` still tries to open it is a second signal."
  - **AI/ML:** "The program is still in the stop that began at t=0."
  - **Minimalism:** "The words of Q5, "when a server starts", already give this."

#### Concerns for the implementation

- **DevOps:** "a wrapper that passes on Ctrl-C can turn one key press into two signals, and then the child loses its grace with no intent."
- **Systems:** "the line must be written by the server and not in the signal handler."
- **AI/ML:** "with two servers, one signal gives two different lines, one from each server; each line must name its server or its address." The panel did not vote on this. The spec requires no address in a drain line.
- **Systems:** "a program that calls `serve` in a loop never ends by single signals, so a person must send two to one server".

#### AI-First Review

The moderator scored the result: 5/5 pass.

- **Learnability:** pass. One rule: the first signal asks, the second one ends the process. Timelines show each case.
- **Consistency:** pass. §4.4.8 has the same rule for a program with no server.
- **Generability:** pass. A program writes no code for it.
- **Debuggability:** pass. Each first signal that a server holds gives a stderr line that says what the next one does. The dropped requests are in no line (the Q3 dissent).
- **Token efficiency:** pass. There is no new API and no option.

### Final Spec

§4.4.2 *A second signal* and *What the server writes to stderr*, and §4.4.8 *A limited child does not outlive this program*.

```
t=0   SIGTERM   the drain starts; a limited child gets no signal
t=1   SIGTERM   SIGKILL to each limited group; the process ends, exit code 143
```

- SIGTERM and SIGINT count together, for the process. `stop_on` and a signal that a trap holds do not count.
- The first signal in a `stop_on` drain gives one stderr line and changes nothing else. The second one ends the process.
- A second signal writes no line.
- The count goes on after `serve` returns. It starts again at zero at the moment when a server opens its port, if no other server runs at that moment. After the exit of the program has started it does not start again: the rule of §4.4.8 for a second signal holds.
- After `main` has returned, a second signal does not change the exit code.

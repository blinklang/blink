[< All Decisions](../DECISIONS.md)

# Signals and a Child With No Limit: Design Rationale

§4.4.8 says what SIGINT, SIGTERM and SIGHUP do when a limited child is alive. For a child with no limit it said only that the child stays in the process group of the program. The compiler gave two results for `process.run`: a child with open output got nothing and the program ended at once, and a child that had closed its output got a SIGINT and held the program until it ended.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and then voted. The first question was whether the spec must say anything at all. There was no debate round: every seat named the same first choice. The ballot also held each second choice.

#### Phase A: Independent proposals

- **Systems:** "Today the result depends on whether the child closed its output." "No user can predict that." On an orphan: "This is real, but smaller than it looks". Second choice: `run` sends the signal on and waits.
- **Web/Scripting:** "**A child can never hold the program against Ctrl-C.** This is the strongest reason for P1: Ctrl-C that seems dead is the worst result for a script author." Second choice: `run` sends the signal on and waits, and a second signal ends the program.
- **PLT:** "A signal to this program does to this program what it does when no child runs." "With a forward, a library that calls `run` in a task changes what SIGINT does to all other tasks." Second choice: send the signal on one time to each child, from `run` and from `spawn`, and do not wait.
- **DevOps:** "So most supervisors act on a group, a unit or a container. The gap is a sender that knows one pid: a small CI runner, or a parent script with `kill $!`." Second choice: send it on one time, for `run` only.
- **AI/ML:** "I sent SIGINT to a `sh -c "sleep 2; echo went on"` alone: bash waited for `sleep`, printed "went on" and ended with 0 (ran). So "the child gets SIGINT" does not mean "the child ends"." Second choice: `run` ends the child with SIGTERM, 5 s and SIGKILL.
- **Minimalism:** "With a limit, the runtime owns the child. With none, it does not." On sending it on and waiting: "This would be a second copy of that rule with other numbers."

DevOps also asked for a rule for a program that is process 1 of a container. That is a separate question, and this ruling does not answer it.

#### Phase C: Final vote

**What does the program do, and what does the child get?** The runtime sends nothing and does not wait, 6-0. The other options were: send the signal on and wait; send it on one time and do not wait; end the child with SIGTERM and SIGKILL; say nothing in the spec.

- **Systems:** "With A the kernel does all the work: the default action ends the program, and the runtime needs no handler, no table of live children, no pid that can be stale and no test of the sender."
- **Web/Scripting:** "A script author can learn one sentence and predict each case: the call, the signal and the output of the child do not matter."
- **PLT:** "`run` stays equal to `spawn` then `wait`, and the effect row stays true: only `Process.Signal` sends a signal and only `Process.Trap` takes one."
- **DevOps:** "A supervisor needs one thing from a program after SIGTERM: that it ends in a known time with a known code. A gives that for each child".
- **AI/ML:** "W, S and K each add a case that the caller cannot see in the code, and K, my Phase A second choice, copies what `limits` already does."
- **Minimalism:** "The spec already has one tool that does the full job, a limit, and a second, weaker one is not worth its rules."

Every seat had the same concern. In the words of **Systems:** "a `kill` of the program's pid alone leaves a quiet child alive with no owner, and it can hold a port, a lock or a CPU with no message to the user, so the `limits` example must stand next to the rule." The section shows that example.

On a trap that opens during the grace of a limited child, **PLT:** "A trap that opens in that time must not take the first signal or cancel the end."

On "end with the program, but no deadline", **Web/Scripting:** "I accept it now. If users ask for it, a field on `ChildLimits` is a separate topic."

### Final Spec

```blink
fn main() {
    let _ = process.run("sh", ["-c", "sleep 2; touch done.txt"])
    io.println("still here")
}
// kill -TERM with the pid of the program: it ends at once with 143, and done.txt comes after 2 s
```

- `run` and `spawn` have the same rule, for SIGINT (130), SIGTERM (143) and SIGHUP (129). The output of the child and what it does with a signal change nothing.
- A terminal Ctrl-C reaches the child one time, from the terminal.
- The action in force when the signal arrives decides. A trap or a server that starts later never sees that signal.
- A signal that was ignored when the program started stays ignored.
- When limited children are alive too, the program ends them first. The child with no limit gets nothing and adds no wait.
- A child that must end with the program needs a limit.

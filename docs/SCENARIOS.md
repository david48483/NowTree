# Scenarios

These tests run whole networks with the real network code in the
[simulator](SIMULATOR.md). Each scenario runs with 20 seeds. Another seed gives
other places, other losses and other random times. A scenario passes only if all
20 runs pass.

**These are results of a simulation.** For real boards, see [BOARD_TESTS.md](BOARD_TESTS.md).

Without another note, a network has a root and 19 nodes, a round of 5 seconds and
no extra loss. The last column shows the worst of the 20 runs.

| No. | What happens | What must be true | Worst run |
|---|---|---|---|
| 1 | 20 nodes start without a root | One tree and one leader within 5 rounds | 1.9 s |
| 2 | A real root starts later | All nodes are under it within 3 rounds | 8.7 s |
| 3 | The root goes away and comes back | One temporary leader, then the root again, no loop that stays | leader after 16.0 s, back after 4.2 s |
| 4 | The root restarts within a second | Nobody rejects its messages, and all indexes stay | passed |
| 5 | A node in the middle fails | Its children have another parent within 4 rounds | 5.0 s |
| 6 | 20% loss, for half an hour | At least 99% of the nodes have a status from the last 3 rounds | 100% |
| 7 | Commands to single nodes, 20% loss | No command runs twice, and the reported result is right | 1360 of 1360 confirmed |
| 8 | Commands to groups, half of the runs with 20% loss | All members run it once, and nobody else | passed |
| 9 | The router changes its channel | All statuses are back within 5 rounds | 15.0 s |
| 10 | A node misses the move | It finds the network alone | 25.0 s |
| 11 | The router goes away | Nobody changes the channel, and the network works | passed |
| 12 | A node starts between two islands on different channels | One network | 9.6 s |
| 13 | Two islands come into range, and no board starts | One network within 3 minutes | 74 s |
| 14 | Two networks on one channel, with the same name | No message and no channel move crosses over | passed |
| 15 | Recorded, changed, cut and random messages | None has an effect | 547,190 messages |
| 16 | 320 nodes in 32 groups, round of 10 s | At least 95% have a status from the last 3 rounds | 100% |
| 17 | 320 nodes start at the same moment | The network becomes stable | tree after 32.2 s, all statuses after 41.6 s |
| 18 | The router moves while the root is off | The root finds it and moves all nodes | 12.3 s |
| 19 | The router moves while some nodes are off | They find the network alone | 16.9 s |
| 20 | The router moves 10 times in 24 hours, 20% loss | No node stays outside, without a restart | 10.1 s for one move |
| 21 | The router goes back during the move | All end on one channel | 11.1 s |
| 22 | All scenarios with a move or a lost board | The history has the right reason | passed |
| 23 | One hour without changes | Each timer sends a message. No wake-up is useless | 10.1 wake-ups in a second |
| 24 | Power failure: all on battery, router off for 2 hours | The network works, no channel change, online again | 5.5 s |
| 25 | The same, and the router returns on another channel | All move, and the history shows `RouterMoved` | 10.0 s |
| 26 | Power failure, and only half of the nodes have a battery | They build a new tree, and the others return later | tree after 15.6 s, all back after 23.8 s |
| 27 | Boards with ESP-NOW V1 and V2 in one network | No large message goes to a V1 board, and the error is clear | passed |
| 28 | A node loses its flash memory, and later the root does. Half of the runs with 20% loss | They get their last number and all statuses are back, without help | node after 11.5 s, root after 13.0 s |
| 29 | The same with a node at the end of a row, and only boards further up remember it | The number comes down hop by hop | 16.1 s |
| 30 | A node was off for 24 hours | It returns with its own counter, and nobody has to send a LAST_NUMBER | 5.1 s |
| 31 | Recorded LAST_NUMBER messages, also for a node that was erased again | None changes a counter | 1,920 messages |
| 32 | A node restarts, and somebody repeats its recorded commands and ASSIGN messages. Half of the runs with 20% loss | No old command runs, and a new one still does | 1,252,500 messages, new command after 7.3 s |
| 33 | A node hears the root well, but every third message to the root fails. Another board could pass them on | The node uses the other board, at most 6 changes of the parent in 30 minutes | 3 changes, 79% of the time with the other board |
| 34 | The root of 5 nodes restarts 15 times, sometimes two times in a row, 5% loss | All nodes are back within 30 s, and no old message looks like a loop | 10.9 s, on average 0.9 s |

Notes:

- **28, 29 and 31:** the boards start with high numbers. So an erased board always begins below
  its old number, which is the hard case.
- **16:** the root was in the middle of a square of 170 m. The longest path had 4
  hops. Near the root, the channel use by the formula in [COST.md](COST.md) was up
  to 17.2%, and there was a signal in the air for up to 12.7% of the time.
- **22:** there is no separate test. The other scenarios check it.
- **23:** most wake-ups are messages from neighbors. A node with its radio on
  gets every BEACON in range.

## Run them

```
pio test -e native_scenarios
```

This takes several minutes. Set `NOWTREE_ONLY` to the name of one test, or
`NOWTREE_SEEDS` to some of the seeds:

```
NOWTREE_ONLY=test_large_network NOWTREE_SEEDS=6-10 pio test -e native_scenarios -v
```

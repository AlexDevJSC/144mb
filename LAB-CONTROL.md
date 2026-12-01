# NT-Native Lab control

Dedicated control branch, not intended for merge into main. The Fedora QA agent polls `lab-request.json` and main. Each request specifies a unique id, exact current SHA of main or feature/*, and one fixed profile: quick, registry-network, audio-input, full. Only one outstanding request at a time; update after acknowledgment. Do not put credentials or shell commands in this branch. Never run fork revisions. The agent reports local headless results on its GitHub issue when configured with an Issues-only token. Hardware tests are not covered by this agent.

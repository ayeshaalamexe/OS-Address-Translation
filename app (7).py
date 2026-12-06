"""Streamlit dashboard for the Topic 10 address-translation simulator.

It does not re-implement anything: it runs the C program (./translate) and
shows its output. The C code stays the real project; this is only the UI.

Run:  pip install -r requirements.txt
      streamlit run app.py
"""
import os
import re
import subprocess

import pandas as pd
import streamlit as st

HERE = os.path.dirname(os.path.abspath(__file__))
EXE = os.path.join(HERE, "translate")
MODES = ["IA-32", "PAE", "x86-64"]

EXAMPLES = {
    "IA-32": [("Normal page", "0010", "00003025"), ("Same page (TLB hit)", "0010", "00003FFF"),
              ("4 MB page", "0020", "00812345"), ("Segment fault", "0010", "00100000"),
              ("Page fault", "0010", "00000000")],
    "PAE": [("Frame above 4 GB", "0020", "C0403025"), ("Same page (TLB hit)", "0020", "C0403FFF"),
            ("2 MB page", "0020", "801234AB"), ("PDPT fault", "0020", "40000000"),
            ("Table fault", "0020", "C0404000")],
    "x86-64": [("User page", "", "00007F1234567ABC"), ("Same page (TLB hit)", "", "00007F1234567DEF"),
               ("2 MB page", "", "00007F00002ABCDE"), ("1 GB page", "", "0000000040123456"),
               ("Non-canonical", "", "0000800000000000")],
}


def ensure_built():
    """Compile the C program the first time."""
    if not os.path.exists(EXE):
        r = subprocess.run(["gcc", "-Wall", "-o", EXE, os.path.join(HERE, "address_translation.c")],
                           capture_output=True, text=True)
        if r.returncode:
            st.error("Could not compile address_translation.c:\n" + r.stderr)
            st.stop()


def run_session(cmds, size):
    """Replay every translation in ONE C process, so the TLB keeps its state."""
    lines = ["8", str(size)]
    for mode, sel, off in cmds:
        lines.append(str(MODES.index(mode) + 1))
        lines.append(f"{sel} {off}".strip())
    lines += ["6", "0"]
    p = subprocess.run([EXE], input="\n".join(lines) + "\n", text=True,
                       capture_output=True, cwd=HERE, timeout=20)
    return p.stdout


HEAD = re.compile(r"^\[(IA-32|PAE|x86-64)\] ")
STAT_HEAD = re.compile(r"^=== (IA-32|PAE|x86-64): ")
STAT = re.compile(r"hits=(\d+) misses=(\d+) faults=(\d+)")


def parse(out):
    """Cut the C output into one block per translation, plus the statistics."""
    blocks, stats, cur, stat_mode = [], {}, None, None
    for line in out.splitlines():
        if HEAD.match(line):
            cur = [line]
            blocks.append(cur)
        elif cur is not None and line.startswith("  "):
            cur.append(line)
        else:
            cur = None
        m = STAT_HEAD.match(line)
        if m:
            stat_mode = m.group(1)
        s = STAT.search(line)
        if s and stat_mode:
            stats[stat_mode] = tuple(int(x) for x in s.groups())
    return blocks, stats


st.set_page_config(page_title="Address Translation Dashboard", layout="wide")
ensure_built()
ss = st.session_state
ss.setdefault("cmds", [])

st.title("Address Translation Dashboard")
st.caption("Topic 10: IA-32, PAE and x86-64 with a TLB. This page runs the C simulator and shows its output.")

with st.sidebar:
    mode = st.radio("Mode", MODES)
    size = st.selectbox("TLB size (entries)", [1, 2, 4, 8, 16, 32, 64], index=2)
    if st.button("Reset session (flush TLB, clear history)"):
        ss.cmds = []
    st.caption("Changing the TLB size replays your translations with the new size.")

tab1, tab2, tab3 = st.tabs(["Translate", "Run all examples", "TLB experiment"])

with tab1:
    is64 = mode == "x86-64"
    c1, c2 = st.columns(2)
    sel = "" if is64 else c1.text_input("Segment selector (hex)", "0010", key=f"sel_{mode}")
    off = c2.text_input("Virtual address (hex)" if is64 else "Offset (hex)",
                        "00007F1234567ABC" if is64 else "00003025", key=f"off_{mode}")
    if st.button("Translate", type="primary"):
        if re.fullmatch(r"[0-9a-fA-F]{1,16}", off.strip()) and (is64 or re.fullmatch(r"[0-9a-fA-F]{1,4}", sel.strip())):
            ss.cmds.append((mode, sel.strip(), off.strip()))
        else:
            st.warning("Enter valid hexadecimal values.")

    st.write("Examples")
    cols = st.columns(len(EXAMPLES[mode]))
    for i, (label, s, o) in enumerate(EXAMPLES[mode]):
        if cols[i].button(label, key=f"ex_{mode}_{i}"):
            ss.cmds.append((mode, s, o))

    out = run_session(ss.cmds, size) if ss.cmds else ""
    blocks, stats = parse(out)
    if blocks:
        last = blocks[-1]
        result = [l.strip() for l in last if "RESULT" in l]
        if result:
            st.success(result[0])
        else:
            st.error(last[-1].strip())
        st.code("\n".join(last), language=None)
        if mode in stats:
            h, m, f = stats[mode]
            ratio = 100.0 * h / (h + m) if h + m else 0.0
            a, b, c, d = st.columns(4)
            a.metric("TLB hits", h)
            b.metric("TLB misses", m)
            c.metric("Faults", f)
            d.metric("Hit ratio", f"{ratio:.1f}%")
        if len(blocks) > 1:
            with st.expander("Earlier translations in this session"):
                for blk in reversed(blocks[:-1]):
                    st.code("\n".join(blk), language=None)
    else:
        st.info("Press Translate or an example button.")

with tab2:
    if st.button("Run all worked examples"):
        p = subprocess.run([EXE, "--demo"], capture_output=True, text=True, cwd=HERE, timeout=20)
        st.code(p.stdout, language=None)

with tab3:
    st.write("2000 accesses: 80% to 8 hot pages, 20% spread over 64 pages.")
    if st.button("Run TLB experiment"):
        p = subprocess.run([EXE, "--experiment"], capture_output=True, text=True, cwd=HERE, timeout=30)
        df = pd.read_csv(os.path.join(HERE, "tlb_experiment.csv")).set_index("tlb_size")
        st.line_chart(df[["eat_ia32_ns", "eat_pae_ns", "eat_x86_64_ns"]])
        st.dataframe(df)
        st.code(p.stdout, language=None)

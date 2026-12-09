import pandas as pd
import streamlit as st

from db import (
    enroll,
    get_attendance_logs,
    get_attendance_sessions,
    get_enrollment_state,
    get_users,
    init_db,
)

st.set_page_config(
    page_title="Biometric Attendance System",
    page_icon="🛡️",
    layout="wide",
)

init_db()


def fmt_time(ts):
    """'2026-11-18 08:05:00' -> '8:05 AM'; anything blank stays blank.

    Blank has to cover None, NaN and NaT. pandas 3.x string columns store
    missing values as NaN, and bool(NaN) is True, so a plain `if not ts` lets
    NaN through -- pd.to_datetime(NaN) is NaT, and NaT.strftime() raises.
    """
    try:
        t = pd.to_datetime(ts)
    except (TypeError, ValueError):
        return "—"
    if pd.isna(t):
        return "—"
    return t.strftime("%I:%M %p").lstrip("0")


@st.fragment(run_every=1)
def live_attendance_logs(date_str):
    st.subheader("📋 Attendance Logs")
    st.caption("One row per entry/exit — newest on top. A repeat scan opens a new row.")
    rows = get_attendance_sessions(date_str)       # one row per visit, newest first
    df = pd.DataFrame(rows, columns=["Name", "Time In", "Time Out"])
    df["Time In"] = df["Time In"].map(fmt_time)
    df["Time Out"] = df["Time Out"].map(fmt_time)

    st.dataframe(df, hide_index=True, column_config={
        "Name": st.column_config.Column("Name", width="medium"),
        "Time In": st.column_config.Column("Time In", width="small", alignment="center"),
        "Time Out": st.column_config.Column("Time Out", width="small", alignment="center"),
    })
    st.download_button(
        label="Export as CSV",
        data=df.to_csv(index=False).encode("utf-8"),
        file_name=f"attendance_{date_str}.csv",
        mime="text/csv",
    )

    with st.expander("Raw scan log (audit)"):
        raw = get_attendance_logs()
        if raw:
            raw_df = pd.DataFrame(raw, columns=["Name", "Event Type", "Timestamp"])
            st.dataframe(raw_df, hide_index=True)
        else:
            st.info("No scans yet.")


@st.fragment(run_every=0.5)
def enrollment_status():
    st.subheader("👤 User Registration")
    name = get_enrollment_state()
    if name is not None:
        st.warning(f"⏳ **Enrollment in Progress:** Waiting for **{name}** to scan their finger...")


@st.fragment(run_every=0.5)
def enrollment_watcher():
    """Bring the form back once an enrollment finishes.

    enrollment_form() lives in the main script on purpose, so it isn't rebuilt
    on a timer and doesn't lose focus mid-typing. The trade-off is that the
    main script only re-runs on interaction, so it never notices the
    enrollment state clearing -- the form would stay hidden until a manual
    refresh. This fragment watches that one transition and nudges a full rerun.
    """
    if st.session_state.get("enroll_busy_render") and get_enrollment_state() is None:
        st.rerun()


def enrollment_form():
    # Not inside an auto-refresh fragment: rebuilding it 3x/second steals focus
    # while the operator is typing.
    #
    # This key records what the MAIN script last rendered. It is deliberately
    # written here and not by the watcher fragment: a timer-only fragment run
    # does not re-execute this function, so the key stays at its last
    # full-script value -- which is exactly what the watcher compares against.
    busy = get_enrollment_state() is not None
    st.session_state["enroll_busy_render"] = busy
    if busy:                                       # busy -> the status banner takes over
        return
    with st.form("reg_form", clear_on_submit=True, border=False):
        col1, col2 = st.columns([3, 1])
        with col1:
            name = st.text_input("Full Name", placeholder="e.g., Howard Justin C. Rosales",
                                 autocomplete="off", label_visibility="collapsed")
        with col2:
            submitted = st.form_submit_button("Enroll", use_container_width=True)
        if submitted:
            if name.strip():
                enroll(name.strip())               # main.py picks it up and commands the slot
                st.rerun()
            else:
                st.error("Please enter a valid name before enrolling.")


@st.fragment(run_every=1)
def live_registered_users():
    st.subheader("👥 Registered Users")
    users = get_users()
    if users:
        df = pd.DataFrame(users, columns=["Name", "Slot ID"])
        st.dataframe(df, hide_index=True, column_config={
            "Name": st.column_config.Column("Name", width="medium"),
            "Slot ID": st.column_config.Column("Slot ID", width="small"),
        })
    else:
        st.info("No registered users available.")


st.title("🛡️ Biometric Enrollment System")
st.caption("This is a simple biometric enrollment system built with Streamlit and SQLite.")
st.divider()

att_date = st.date_input("Date", value="today", key="att_date")
live_attendance_logs(att_date.strftime("%Y-%m-%d"))
st.divider()
enrollment_status()
enrollment_form()
enrollment_watcher()
st.divider()
live_registered_users()

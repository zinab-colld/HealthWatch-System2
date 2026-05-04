import customtkinter as ctk
import firebase_admin
from firebase_admin import credentials, db
import threading
import time
import json
import requests
import os
from datetime import datetime
from tkinter import messagebox
import math
import winsound

# ─────────────────────────────────────────────
#  إعدادات Firebase
# ─────────────────────────────────────────────
FIREBASE_URL  = "https://healthwatch-9e675-default-rtdb.firebaseio.com/"
FIREBASE_CRED = "serviceAccountKey.json"
DEVICE_ID     = "watch_001"

# ─────────────────────────────────────────────
#  ثوابت تصميم
# ─────────────────────────────────────────────
ctk.set_appearance_mode("dark")
ctk.set_default_color_theme("blue")

COLOR_BG       = "#0f1117"
COLOR_CARD     = "#1a1d2e"
COLOR_CARD2    = "#16213e"
COLOR_ACCENT   = "#00b4d8"
COLOR_GREEN    = "#2ec4b6"
COLOR_YELLOW   = "#ffd166"
COLOR_RED      = "#ef233c"
COLOR_TEXT     = "#e2e8f0"
COLOR_TEXT_DIM = "#94a3b8"
FONT_TITLE     = ("Segoe UI", 22, "bold")
FONT_VALUE     = ("Segoe UI", 36, "bold")
FONT_LABEL     = ("Segoe UI", 12)
FONT_SMALL     = ("Segoe UI", 10)
FONT_BTN       = ("Segoe UI", 13, "bold")

# ─────────────────────────────────────────────
#  كلاس واجهة القيم الحيوية
# ─────────────────────────────────────────────
class VitalCard(ctk.CTkFrame):
    def __init__(self, master, title, unit, icon,
                 normal_range, color=COLOR_GREEN, **kwargs):
        super().__init__(master,
                         fg_color=COLOR_CARD,
                         corner_radius=16,
                         **kwargs)

        self.title        = title
        self.unit         = unit
        self.icon         = icon
        self.normal_range = normal_range
        self._color       = color
        self._history     = []

        self._build_ui()

    def _build_ui(self):
        top = ctk.CTkFrame(self, fg_color="transparent")
        top.pack(fill="x", padx=16, pady=(14, 0))

        ctk.CTkLabel(top, text=self.icon, font=("Segoe UI", 22),
                     text_color=self._color).pack(side="left")

        ctk.CTkLabel(top, text=f"  {self.title}",
                     font=FONT_LABEL,
                     text_color=COLOR_TEXT_DIM).pack(side="left")

        self.value_label = ctk.CTkLabel(self, text="--",
                                        font=FONT_VALUE,
                                        text_color=self._color)
        self.value_label.pack(pady=(4, 0))

        ctk.CTkLabel(self, text=self.unit,
                     font=FONT_SMALL,
                     text_color=COLOR_TEXT_DIM).pack()

        self.status_bar = ctk.CTkProgressBar(self, height=6,
                                             fg_color="#2d3748",
                                             progress_color=self._color)
        self.status_bar.set(0)
        self.status_bar.pack(fill="x", padx=16, pady=(0, 14))

    def update_value(self, value):
        self._history.append(value)

        lo, hi = self.normal_range
        try:
            v = float(value)
            if lo <= v <= hi:
                color    = COLOR_GREEN
                progress = (v - lo) / (hi - lo)
            elif v < lo:
                color    = COLOR_YELLOW
                progress = 0.05
            else:
                color    = COLOR_RED
                progress = 0.95
        except:
            color    = COLOR_TEXT_DIM
            progress = 0

        self.value_label.configure(text=value, text_color=color)
        self.status_bar.configure(progress_color=color)
        self.status_bar.set(max(0.02, min(progress, 1.0)))


# ─────────────────────────────────────────────
#  نافذة الإنذار
# ─────────────────────────────────────────────
class AlertWindow(ctk.CTkToplevel):
    def __init__(self, master, alert_type, message, on_respond, on_dismiss):
        super().__init__(master)
        self.title("⚠️  HEALTH ALERT")
        self.geometry("500x340")
        self.configure(fg_color=COLOR_BG)
        self.attributes("-topmost", True)

        self._on_respond = on_respond
        self._on_dismiss = on_dismiss
        self._seconds    = 30
        self._running    = True

        self._build_ui(alert_type, message)
        self._tick()

    def _build_ui(self, alert_type, message):
        ctk.CTkLabel(self, text="⚠️", font=("Segoe UI", 50)).pack(pady=(20, 0))

        ctk.CTkLabel(self, text=alert_type,
                     font=("Segoe UI", 18, "bold"),
                     text_color=COLOR_RED).pack()

        ctk.CTkLabel(self, text=message,
                     font=FONT_LABEL,
                     wraplength=440).pack(pady=8)

        self.countdown = ctk.CTkLabel(self,
                                      text="Emergency in: 30s",
                                      font=("Segoe UI", 15, "bold"),
                                      text_color=COLOR_YELLOW)
        self.countdown.pack(pady=4)

        # ✅ إصلاح: أزرار داخل frame عشان تظهر صح
        btn_frame = ctk.CTkFrame(self, fg_color="transparent")
        btn_frame.pack(pady=12)

        ctk.CTkButton(btn_frame, text="OK",
                      fg_color=COLOR_GREEN,
                      command=self._respond).pack(side="left", padx=8)

        ctk.CTkButton(btn_frame, text="Emergency",
                      fg_color=COLOR_RED,
                      command=self._dismiss).pack(side="left", padx=8)

    def _tick(self):
        if not self._running:
            return

        self.countdown.configure(text=f"Emergency in: {self._seconds}s")
        self._seconds -= 1

        if self._seconds < 0:
            self._dismiss()
            return

        self.after(1000, self._tick)

    def _respond(self):
        self._running = False
        self.destroy()
        self._on_respond()

    def _dismiss(self):
        self._running = False
        self.destroy()
        self._on_dismiss()


# ─────────────────────────────────────────────
#  الداشبورد
# ─────────────────────────────────────────────
class HealthWatchDashboard(ctk.CTk):
    def __init__(self):
        super().__init__()

        self._alert_shown = False
        self._last_beep   = False

        self.title("HealthWatch Dashboard - Zinab-Dev")
        self.geometry("1080x700")
        self.configure(fg_color=COLOR_BG)

        self._build_ui()
        self._connect_firebase()

    def _build_ui(self):
        # Header
        header = ctk.CTkFrame(self, fg_color="transparent")
        header.pack(fill="x", padx=40, pady=30)

        ctk.CTkLabel(header, text="PATIENT REAL-TIME MONITOR",
                     font=("Segoe UI", 24, "bold"),
                     text_color="white").pack(side="left")

        self.alert_lbl = ctk.CTkLabel(header, text="OK",
                                      font=("Segoe UI", 16, "bold"),
                                      text_color=COLOR_GREEN)
        self.alert_lbl.pack(side="right")

        self.alert_type_lbl = ctk.CTkLabel(header, text="",
                                           font=("Segoe UI", 12),
                                           text_color=COLOR_TEXT_DIM)
        self.alert_type_lbl.pack(side="right", padx=20)

        # Grid for Vital Cards
        grid = ctk.CTkFrame(self, fg_color="transparent")
        grid.pack(fill="both", expand=True, padx=40)
        grid.columnconfigure((0, 1), weight=1, pad=20)

        self.card_bpm = VitalCard(grid, "Heart Rate", "BPM", "❤️", (60, 100))
        self.card_bpm.grid(row=0, column=0, sticky="nsew", pady=10, padx=10)

        self.card_temp = VitalCard(grid, "Body Temp", "°C", "🌡️", (36.0, 37.5))
        self.card_temp.grid(row=0, column=1, sticky="nsew", pady=10, padx=10)

    def _connect_firebase(self):
        try:
            cred_path = os.path.join(os.path.dirname(__file__), 'serviceAccountKey.json')
            if not firebase_admin._apps:
                cred = credentials.Certificate(cred_path)
                firebase_admin.initialize_app(cred, {
                    'databaseURL': 'https://healthwatch-9e675-default-rtdb.firebaseio.com/'
                })

            db.reference('watch_001').listen(self._on_data_change)
        except Exception as e:
            print(f"Firebase Connection Error: {e}")

    def _on_data_change(self, event):
        data = event.data
        if not data:
            return

        if "heart_rate" in data:
            self.card_bpm.update_value(data["heart_rate"])
        if "temperature" in data:
            self.card_temp.update_value(data["temperature"])

        if "alerts" in data:
            self._handle_alerts(data["alerts"])

    # ✅ إصلاح: كانت عندها مسافة زيادة قبل def
    def _handle_alerts(self, alerts):
        active     = alerts.get("alert_active", False)
        emergency  = alerts.get("emergency_called", False)
        alert_type = alerts.get("type", "")

        if emergency:
            self._last_beep = False
            self.alert_lbl.configure(text="🚑 EMERGENCY CALLED",
                                     text_color=COLOR_RED)
        elif active:
            self.alert_lbl.configure(text="⚠️ ALERT ACTIVE",
                                     text_color=COLOR_YELLOW)
            self.alert_type_lbl.configure(text=alert_type)

            if not self._last_beep:
                winsound.Beep(1200, 500)
                self._last_beep = True
        else:
            self._alert_shown = False
            self._last_beep   = False
            self.alert_lbl.configure(text="OK", text_color=COLOR_GREEN)
            self.alert_type_lbl.configure(text="")


# ─────────────────────────────────────────────
if __name__ == "__main__":
    app = HealthWatchDashboard()
    app.mainloop()
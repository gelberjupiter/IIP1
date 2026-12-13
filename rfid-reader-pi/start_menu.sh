#!/usr/bin/env bash
# IIP – RFID/NFC-Projekt (HSLU) · RFID-Reader Startskript

sleep 10
cd /home/iip
source /home/iip/tft/bin/activate
exec python /home/iip/pm3_menu.py

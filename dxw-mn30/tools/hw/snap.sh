#!/bin/sh
# snap.sh out.jpg [skipframes]  -- IPEVO only, by name; refuse anything not 1600x1200
out=$1; n=${2:-45}
ffmpeg -hide_banner -loglevel error -f avfoundation -pixel_format uyvy422 -framerate 15.000015 -video_size 1600x1200 -i "IPEVO Ziggi-HD:none" -vf "select=gte(n\,$n)" -frames:v 1 -y "$out" 2>&1 | grep -v -i "warn\|continuity"
sz=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 "$out" 2>/dev/null)
if [ "$sz" != "1600,1200" ]; then echo "WRONG CAMERA ($sz) - deleted"; rm -f "$out"; exit 1; fi
echo "ok $out"

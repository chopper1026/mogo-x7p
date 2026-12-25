# SPDX-License-Identifier: GPL-3.0-only
"""Check every day of the shipped E4P data set. Pass --e4p to regenerate the oracle."""
import argparse
import ctypes as ct
import datetime
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[2]
TEXT='yi ji wealth clash sha joy fortune auspicious inauspicious officer guardian guardian_type'.split()
class Date(ct.Structure):
    _fields_=([(name,ct.c_int) for name in
              'year month day weekday days first_weekday lunar_year lunar_month lunar_day year_cycle month_cycle day_cycle'.split()]
              + [(name,ct.c_char_p) for name in TEXT]
              + [(name+'_buf',ct.c_char*n) for name,n in zip(('yi','ji','auspicious','inauspicious'),(240,240,112,112))])

def check(temp,e4p):
    lib=temp/'calendar.so'
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-shared','-fPIC',
                    'src/mogo/services/calendar.c','-o',lib],cwd=ROOT,check=True)
    model=ct.CDLL(str(lib))
    integer=ct.c_int
    model.calendar_date.argtypes=[integer]*3+[ct.POINTER(Date)]
    model.calendar_date.restype=ct.c_bool
    model.calendar_term.argtypes=[integer]*3+[ct.POINTER(integer)]
    model.calendar_term.restype=ct.c_char_p
    model.calendar_solar_term_for_date.argtypes=[integer]*3
    model.calendar_lunar_text.argtypes=[ct.POINTER(Date),ct.c_bool,ct.c_char_p,ct.c_uint]
    model.calendar_lunar_text.restype=None
    rows=None
    if e4p:
        oracle=temp/'oracle.json'
        lunar=e4p/'tools/vendor/lunar-javascript/lunar.cjs'
        assert hashlib.sha256(lunar.read_bytes()).hexdigest()=='9750324bfe1aa63c146f8c72b1143df924466c11c8a5277d7d9225c541a18aaa'
        subprocess.run(['node',e4p/'tools/generate_calendar_data.cjs','--check','--oracle',oracle],check=True)
        rows=json.loads(oracle.read_text())
        assert len(rows)==36525
    total=hashlib.sha256()
    info=Date()
    label=ct.create_string_buffer(64)
    terms=0
    for i in range(36525):
        day=datetime.date(2000,1,1)+datetime.timedelta(days=i)
        y,m,d=day.year,day.month,day.day
        assert model.calendar_date(y,m,d,ct.byref(info))
        assert info.weekday==(day.weekday()+1)%7 and info.first_weekday==(day.replace(day=1).weekday()+1)%7
        assert info.year_cycle==(info.lunar_year-4)%60
        row=[y,m,d,info.lunar_year,info.lunar_month,info.lunar_day,info.month_cycle,info.day_cycle]
        row.extend(getattr(info,name).decode() for name in TEXT)
        if rows is not None:
            expected=rows[i]
            expected[11]=expected[11][-1]
            assert row==expected,(i,row,expected)
        model.calendar_lunar_text(ct.byref(info),True,label,len(label))
        active=model.calendar_solar_term_for_date(y,m,d)
        assert 0<=active<24 and label.value
        for which in (0,1):
            term_day=integer()
            term=model.calendar_term(y,m,which,ct.byref(term_day))
            if term_day.value==d:
                assert term==label.value and active==(2*(m-1)+which+22)%24
                terms+=1
        total.update(json.dumps(row+[active,label.value.decode()],ensure_ascii=False).encode()+b'\n')
    assert terms==2400
    for args in [(1999,12,31),(2100,1,1),(2001,2,29),(2026,0,2),(2026,13,1),(2026,1,0)]:
        assert not model.calendar_date(*args,ct.byref(info)) and not info.year
        assert model.calendar_solar_term_for_date(*args)==-1
    assert total.hexdigest()=='97042cce83755543e22a780f33a4dab39b012464401b1ae915e323930ab97de0'
    print('PASS 36525 dates, 2400 terms, civil and lunar labels, Ganzhi and folk data', total.hexdigest(),
          'E4P oracle' if rows else 'frozen regression')

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--e4p',type=Path)
    options=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='x7p-calendar-model-') as folder:
        check(Path(folder),options.e4p.resolve() if options.e4p else None)

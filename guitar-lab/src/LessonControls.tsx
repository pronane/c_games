import { gradeLabel, type Grade, type Lesson } from "./arrangement";

type Props = {
  grade: Grade;
  lessonId: string;
  lessons: Lesson[];
  disabled?: boolean;
  onGrade: (grade: Grade) => void;
  onLesson: (id: string) => void;
};

const GRADES: Grade[] = ["full", "intermediate", "beginner"];

export default function LessonControls({ grade, lessonId, lessons, disabled, onGrade, onLesson }: Props) {
  return (
    <div className="lesson-controls">
      <div className="segmented" role="radiogroup" aria-label="Difficulty">
        {GRADES.map((g) => (
          <button
            key={g}
            type="button"
            role="radio"
            aria-checked={grade === g}
            className={grade === g ? "chosen" : ""}
            disabled={disabled}
            onClick={() => onGrade(g)}
          >
            {gradeLabel(g)}
          </button>
        ))}
      </div>
      <label className="part-picker">
        Lesson
        <select
          id="lesson-select"
          aria-label="Song lesson"
          value={lessonId}
          disabled={disabled}
          onChange={(e) => onLesson(e.target.value)}
        >
          <option value="all">Whole song</option>
          {lessons.map((l) => (
            <option key={l.id} value={l.id}>
              {l.name} (bars {l.startBar}–{l.endBar})
            </option>
          ))}
        </select>
      </label>
      <p className="helper">
        {grade === "beginner"
          ? "Beginner: roots or open/power chords on the beat, with simple fretting."
          : grade === "intermediate"
            ? "Intermediate: the same harmony with simpler rhythm and fewer ornaments."
            : "Full: the original notes, timing and fingerings."}{" "}
        Lessons follow named sections when the chart has them, otherwise repeated parts.
      </p>
    </div>
  );
}

import { clsx, type ClassValue } from "clsx";
import { twMerge } from "tailwind-merge";

export function cn(...t_inputs: ClassValue[]) {
    return twMerge(clsx(t_inputs));
}
